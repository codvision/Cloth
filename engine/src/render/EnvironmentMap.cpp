#include "izi/render/EnvironmentMap.h"

#include "izi/scene/Environment.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <stb_image.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <future>
#include <iterator>

namespace izi::ibl {

namespace {

constexpr float kPi = 3.14159265358979f;

float luminance(const glm::vec3& c) {
    return glm::dot(c, glm::vec3(0.2126f, 0.7152f, 0.0722f));
}

glm::vec3 clampBrightness(const glm::vec3& c, float limit) {
    const float l = luminance(c);
    return l > limit ? c * (limit / l) : c;
}

// Sequência de Hammersley: pontos bem espalhados no quadrado unitário.
float radicalInverse(std::uint32_t bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

// Lê um nível fracionário de uma cadeia de mips (trilinear).
glm::vec3 sampleChain(const std::vector<Cube>& chain, const glm::vec3& dir, float lod) {
    const float maxLod = static_cast<float>(chain.size() - 1);
    lod = std::clamp(lod, 0.0f, maxLod);
    const auto low = static_cast<std::size_t>(lod);
    const float t = lod - static_cast<float>(low);
    const glm::vec3 a = chain[low].sample(dir);
    if (t <= 0.0f || low + 1 >= chain.size()) {
        return a;
    }
    return glm::mix(a, chain[low + 1].sample(dir), t);
}

// Uma face de um nível do cubo especular (as faces rodam em paralelo).
void prefilterFace(const std::vector<Cube>& source, Cube& out, int face, float roughness, int samples) {
    const float alpha = std::max(roughness * roughness, 1e-4f);
    const float alpha2 = alpha * alpha;
    const float baseSize = static_cast<float>(source.front().size);
    const float texelSolidAngleAvg = 4.0f * kPi / (6.0f * baseSize * baseSize);
    for (int y = 0; y < out.size; ++y) {
        for (int x = 0; x < out.size; ++x) {
            const glm::vec3 n = faceDirection(face, (static_cast<float>(x) + 0.5f) / static_cast<float>(out.size),
                                              (static_cast<float>(y) + 0.5f) / static_cast<float>(out.size));
            const glm::vec3 up = std::abs(n.z) < 0.999f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
            const glm::vec3 tangent = glm::normalize(glm::cross(up, n));
            const glm::vec3 bitangent = glm::cross(n, tangent);
            glm::vec3 sum(0.0f);
            float weight = 0.0f;
            for (int i = 0; i < samples; ++i) {
                const float u1 = (static_cast<float>(i) + 0.5f) / static_cast<float>(samples);
                const float u2 = radicalInverse(static_cast<std::uint32_t>(i));
                const float phi = 2.0f * kPi * u1;
                const float cosTheta = std::sqrt((1.0f - u2) / (1.0f + (alpha2 - 1.0f) * u2));
                const float sinTheta = std::sqrt(std::max(1.0f - cosTheta * cosTheta, 0.0f));
                const glm::vec3 h = tangent * (sinTheta * std::cos(phi)) + bitangent * (sinTheta * std::sin(phi)) +
                                    n * cosTheta;
                // Visão igual à normal (aproximação usual do pré-filtro: V = N = R).
                const glm::vec3 l = h * (2.0f * glm::dot(n, h)) - n;
                const float nDotL = glm::dot(n, l);
                if (nDotL <= 0.0f) {
                    continue;
                }
                const float d = cosTheta * cosTheta * (alpha2 - 1.0f) + 1.0f;
                const float distribution = alpha2 / (kPi * d * d);
                const float pdf = distribution * 0.25f; // D·(N·H) / (4·V·H), com N = V
                const float sampleSolidAngle = 1.0f / (static_cast<float>(samples) * pdf + 1e-6f);
                const float lod = 0.5f * std::log2(sampleSolidAngle / texelSolidAngleAvg) + 1.0f;
                sum += sampleChain(source, l, lod) * nDotL;
                weight += nDotL;
            }
            out.at(face, x, y) = weight > 0.0f ? sum / weight : source.front().sample(n);
        }
    }
}

std::vector<Cube> mipChain(Cube base) {
    std::vector<Cube> chain;
    chain.push_back(std::move(base));
    while (chain.back().size > 1) {
        chain.push_back(downsample(chain.back()));
    }
    return chain;
}

Baked bake(const std::function<glm::vec3(const glm::vec3&)>& radiance, int supersample, const BakeSettings& s) {
    const int size = std::max(s.size, 4);
    const float limit = s.clampRadiance;
    Cube base = cubeFrom([&](const glm::vec3& dir) { return clampBrightness(radiance(dir), limit); }, size,
                         supersample);
    std::vector<Cube> chain = mipChain(base);

    Baked baked;
    // A irradiância muda devagar: um cubo de 32 já sobra.
    const Cube* small = &chain.front();
    for (const Cube& level : chain) {
        if (level.size >= 16) {
            small = &level;
        }
        if (level.size <= 32) {
            break;
        }
    }
    baked.irradiance = projectIrradiance(*small);
    baked.specular = prefilterSpecular(base, s.levels, s.samples);
    return baked;
}

} // namespace

glm::vec3 faceDirection(int face, float u, float v) {
    const float a = 2.0f * u - 1.0f;
    const float b = 2.0f * v - 1.0f;
    glm::vec3 d;
    switch (face) {
    case 0: d = {1.0f, -b, -a}; break;
    case 1: d = {-1.0f, -b, a}; break;
    case 2: d = {a, 1.0f, b}; break;
    case 3: d = {a, -1.0f, -b}; break;
    case 4: d = {a, -b, 1.0f}; break;
    default: d = {-a, -b, -1.0f}; break;
    }
    return glm::normalize(d);
}

void directionToFace(const glm::vec3& dir, int& face, float& u, float& v) {
    const glm::vec3 a = glm::abs(dir);
    float ma = 0.0f;
    float sc = 0.0f;
    float tc = 0.0f;
    if (a.x >= a.y && a.x >= a.z) {
        ma = a.x;
        face = dir.x >= 0.0f ? 0 : 1;
        sc = dir.x >= 0.0f ? -dir.z : dir.z;
        tc = -dir.y;
    } else if (a.y >= a.z) {
        ma = a.y;
        face = dir.y >= 0.0f ? 2 : 3;
        sc = dir.x;
        tc = dir.y >= 0.0f ? dir.z : -dir.z;
    } else {
        ma = a.z;
        face = dir.z >= 0.0f ? 4 : 5;
        sc = dir.z >= 0.0f ? dir.x : -dir.x;
        tc = -dir.y;
    }
    ma = std::max(ma, 1e-12f);
    u = 0.5f * (sc / ma + 1.0f);
    v = 0.5f * (tc / ma + 1.0f);
}

Cube::Cube(int s) : size(s) {
    for (auto& face : faces) {
        face.assign(static_cast<std::size_t>(s) * static_cast<std::size_t>(s), glm::vec3(0.0f));
    }
}

glm::vec3 Cube::sample(const glm::vec3& dir) const {
    if (size <= 0) {
        return glm::vec3(0.0f);
    }
    int face = 0;
    float u = 0.0f;
    float v = 0.0f;
    directionToFace(dir, face, u, v);
    const float fx = std::clamp(u * static_cast<float>(size) - 0.5f, 0.0f, static_cast<float>(size - 1));
    const float fy = std::clamp(v * static_cast<float>(size) - 0.5f, 0.0f, static_cast<float>(size - 1));
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const int x1 = std::min(x0 + 1, size - 1);
    const int y1 = std::min(y0 + 1, size - 1);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    const glm::vec3 top = glm::mix(at(face, x0, y0), at(face, x1, y0), tx);
    const glm::vec3 bottom = glm::mix(at(face, x0, y1), at(face, x1, y1), tx);
    return glm::mix(top, bottom, ty);
}

float texelSolidAngle(int size, int x, int y) {
    // Área do texel projetada na esfera (soma de quatro "cantos").
    const auto area = [](float a, float b) { return std::atan2(a * b, std::sqrt(a * a + b * b + 1.0f)); };
    const float inv = 1.0f / static_cast<float>(size);
    const float x0 = 2.0f * static_cast<float>(x) * inv - 1.0f;
    const float y0 = 2.0f * static_cast<float>(y) * inv - 1.0f;
    const float x1 = x0 + 2.0f * inv;
    const float y1 = y0 + 2.0f * inv;
    return area(x0, y0) - area(x0, y1) - area(x1, y0) + area(x1, y1);
}

Cube cubeFrom(const std::function<glm::vec3(const glm::vec3&)>& radiance, int size, int supersample) {
    Cube cube(size);
    supersample = std::max(supersample, 1);
    const float inv = 1.0f / static_cast<float>(size * supersample);
    const float weight = 1.0f / static_cast<float>(supersample * supersample);
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                glm::vec3 sum(0.0f);
                for (int sy = 0; sy < supersample; ++sy) {
                    for (int sx = 0; sx < supersample; ++sx) {
                        const float u = (static_cast<float>(x * supersample + sx) + 0.5f) * inv;
                        const float v = (static_cast<float>(y * supersample + sy) + 0.5f) * inv;
                        sum += radiance(faceDirection(face, u, v));
                    }
                }
                cube.at(face, x, y) = sum * weight;
            }
        }
    }
    return cube;
}

Cube downsample(const Cube& cube) {
    const int half = std::max(cube.size / 2, 1);
    if (cube.size <= 1) {
        return cube;
    }
    Cube out(half);
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y < half; ++y) {
            for (int x = 0; x < half; ++x) {
                out.at(face, x, y) = 0.25f * (cube.at(face, 2 * x, 2 * y) + cube.at(face, 2 * x + 1, 2 * y) +
                                              cube.at(face, 2 * x, 2 * y + 1) + cube.at(face, 2 * x + 1, 2 * y + 1));
            }
        }
    }
    return out;
}

glm::vec3 Panorama::texel(int x, int y) const {
    x = ((x % width) + width) % width;
    y = std::clamp(y, 0, height - 1);
    return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
}

void panoramaUv(const glm::vec3& dir, float rotation, float& u, float& v) {
    const glm::vec3 d = glm::normalize(dir);
    float uu = 0.5f + (std::atan2(d.x, d.y) - rotation) / (2.0f * kPi);
    uu -= std::floor(uu);
    u = uu;
    v = std::acos(std::clamp(d.z, -1.0f, 1.0f)) / kPi;
}

glm::vec3 Panorama::sample(const glm::vec3& dir, float rotation) const {
    if (width <= 0 || height <= 0) {
        return glm::vec3(0.0f);
    }
    float u = 0.0f;
    float v = 0.0f;
    panoramaUv(dir, rotation, u, v);
    const float fx = u * static_cast<float>(width) - 0.5f;
    const float fy = std::clamp(v * static_cast<float>(height) - 0.5f, 0.0f, static_cast<float>(height - 1));
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(fy);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    const glm::vec3 top = glm::mix(texel(x0, y0), texel(x0 + 1, y0), tx);
    const glm::vec3 bottom = glm::mix(texel(x0, y0 + 1), texel(x0 + 1, y0 + 1), tx);
    return glm::mix(top, bottom, ty);
}

bool isPanoramaFile(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".hdr" || ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp";
}

std::optional<Panorama> loadPanorama(const std::filesystem::path& path, std::string* error, int maxWidth) {
    const auto failWith = [&](std::string message) -> std::optional<Panorama> {
        if (error) {
            *error = std::move(message);
        }
        return std::nullopt;
    };
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return failWith("arquivo não encontrado");
    }
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        return failWith("arquivo vazio");
    }
    int width = 0;
    int height = 0;
    int channels = 0;
    // stb converte imagens comuns (8 bits, sRGB) para linear com gama 2,2; .hdr já é linear.
    float* data = stbi_loadf_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, 3);
    if (!data) {
        const char* reason = stbi_failure_reason();
        return failWith(std::string("não é uma imagem que a engine lê (") + (reason ? reason : "?") + ")");
    }
    // Reduz imagens grandes: a tela raramente mostra mais que isso do céu.
    const int factor = maxWidth > 0 ? std::max(1, (width + maxWidth - 1) / maxWidth) : 1;
    Panorama panorama;
    panorama.width = std::max(width / factor, 1);
    panorama.height = std::max(height / factor, 1);
    panorama.pixels.resize(static_cast<std::size_t>(panorama.width) * static_cast<std::size_t>(panorama.height));
    const float weight = 1.0f / static_cast<float>(factor * factor);
    for (int y = 0; y < panorama.height; ++y) {
        for (int x = 0; x < panorama.width; ++x) {
            glm::vec3 sum(0.0f);
            for (int sy = 0; sy < factor; ++sy) {
                for (int sx = 0; sx < factor; ++sx) {
                    const int px = std::min(x * factor + sx, width - 1);
                    const int py = std::min(y * factor + sy, height - 1);
                    const float* p = data + (static_cast<std::size_t>(py) * static_cast<std::size_t>(width) +
                                             static_cast<std::size_t>(px)) * 3;
                    // Valores negativos ou não finitos estragariam a filtragem inteira.
                    for (int c = 0; c < 3; ++c) {
                        const float value = p[c];
                        sum[c] += std::isfinite(value) ? std::max(value, 0.0f) : 0.0f;
                    }
                }
            }
            panorama.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(panorama.width) +
                            static_cast<std::size_t>(x)] = sum * weight;
        }
    }
    stbi_image_free(data);
    return panorama;
}

glm::vec3 Irradiance::evaluate(const glm::vec3& n) const {
    return c[0] + c[1] * n.y + c[2] * n.z + c[3] * n.x + c[4] * (n.x * n.y) + c[5] * (n.y * n.z) +
           c[6] * (3.0f * n.z * n.z - 1.0f) + c[7] * (n.x * n.z) + c[8] * (n.x * n.x - n.y * n.y);
}

Irradiance projectIrradiance(const Cube& cube) {
    // Projeção do brilho na base real dos harmônicos (Ramamoorthi e Hanrahan, 2001).
    std::array<glm::vec3, 9> l{};
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y < cube.size; ++y) {
            for (int x = 0; x < cube.size; ++x) {
                const glm::vec3 d = faceDirection(face, (static_cast<float>(x) + 0.5f) / static_cast<float>(cube.size),
                                                  (static_cast<float>(y) + 0.5f) / static_cast<float>(cube.size));
                const glm::vec3 radiance = cube.at(face, x, y) * texelSolidAngle(cube.size, x, y);
                l[0] += radiance * 0.282095f;
                l[1] += radiance * (0.488603f * d.y);
                l[2] += radiance * (0.488603f * d.z);
                l[3] += radiance * (0.488603f * d.x);
                l[4] += radiance * (1.092548f * d.x * d.y);
                l[5] += radiance * (1.092548f * d.y * d.z);
                l[6] += radiance * (0.315392f * (3.0f * d.z * d.z - 1.0f));
                l[7] += radiance * (1.092548f * d.x * d.z);
                l[8] += radiance * (0.546274f * (d.x * d.x - d.y * d.y));
            }
        }
    }
    // Convolução com o cosseno (Â0 = π, Â1 = 2π/3, Â2 = π/4), dividida por π, e as
    // constantes da base embutidas: o shader só multiplica pelos polinômios.
    constexpr float k1 = 2.0f / 3.0f;
    constexpr float k2 = 0.25f;
    Irradiance out;
    out.c[0] = l[0] * 0.282095f;
    out.c[1] = l[1] * (0.488603f * k1);
    out.c[2] = l[2] * (0.488603f * k1);
    out.c[3] = l[3] * (0.488603f * k1);
    out.c[4] = l[4] * (1.092548f * k2);
    out.c[5] = l[5] * (1.092548f * k2);
    out.c[6] = l[6] * (0.315392f * k2);
    out.c[7] = l[7] * (1.092548f * k2);
    out.c[8] = l[8] * (0.546274f * k2);
    return out;
}

std::vector<Cube> prefilterSpecular(const Cube& source, int levels, int samples) {
    levels = std::max(levels, 1);
    const std::vector<Cube> chain = mipChain(source);
    std::vector<Cube> out;
    out.push_back(source);
    for (int level = 1; level < levels; ++level) {
        const int size = std::max(source.size >> level, 1);
        const float roughness = static_cast<float>(level) / static_cast<float>(levels - 1);
        Cube cube(size);
        std::array<std::future<void>, 6> jobs;
        for (int face = 0; face < 6; ++face) {
            jobs[static_cast<std::size_t>(face)] = std::async(std::launch::async, [&, face] {
                prefilterFace(chain, cube, face, roughness, samples);
            });
        }
        for (auto& job : jobs) {
            job.get();
        }
        out.push_back(std::move(cube));
    }
    return out;
}

glm::vec3 ProceduralSky::radiance(const glm::vec3& dir) const {
    glm::vec3 color;
    if (dir.z >= 0.0f) {
        color = glm::mix(horizon, zenith, std::pow(dir.z, 0.55f));
    } else {
        color = glm::mix(horizon, ground, std::min(-dir.z * 3.0f, 1.0f));
    }
    // Clarão em volta do sol, igual ao atmosphereColor de common.glsl.
    const float s = std::max(glm::dot(dir, towardSun), 0.0f);
    const float s2 = s * s;
    const float s4 = s2 * s2;
    const float s32 = std::pow(s, 32.0f);
    return color + sunColor * (sunScatter * (0.12f * s4 + 0.35f * s32));
}

ProceduralSky proceduralSkyOf(const izi::Environment& env) {
    ProceduralSky sky;
    const glm::vec3 sunColor = env.sunColor * std::max(env.sunIntensity, 0.0f);
    const glm::vec3 towardSun = -env.sunDirection();
    sky.zenith = env.skyZenithColor;
    sky.horizon = env.fogColor;
    sky.towardSun = towardSun;
    sky.sunColor = sunColor;
    sky.sunScatter = env.fogSunScatter;
    // Chão genérico (albedo ~0,25) iluminado pelo sol e pelo céu: o que metais refletem embaixo.
    sky.ground = env.groundColor * 0.25f * (sunColor * std::max(towardSun.z, 0.0f) + env.skyColor * env.skyIntensity);
    return sky;
}

Baked bakeProcedural(const ProceduralSky& sky, const BakeSettings& settings) {
    return bake([&](const glm::vec3& dir) { return sky.radiance(dir); }, 2, settings);
}

Baked bakePanorama(std::shared_ptr<const Panorama> panorama, float rotation, float intensity,
                   const BakeSettings& settings) {
    const int size = std::max(settings.size, 4);
    // Amostras por texel suficientes para cobrir os pixels do panorama (sem serrilhado).
    const int supersample =
        panorama ? std::clamp(panorama->width / (4 * size), 1, 4) : 1;
    const Panorama* source = panorama.get();
    Baked baked = bake(
        [&](const glm::vec3& dir) { return source ? source->sample(dir, rotation) * intensity : glm::vec3(0.0f); },
        supersample, settings);
    baked.panorama = std::move(panorama);
    return baked;
}

std::uint16_t toHalf(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint32_t sign = (bits >> 16u) & 0x8000u;
    const std::uint32_t exponentBits = (bits >> 23u) & 0xFFu;
    std::uint32_t mantissa = bits & 0x7FFFFFu;
    if (exponentBits == 0xFFu) { // infinito ou NaN
        return static_cast<std::uint16_t>(sign | 0x7C00u | (mantissa ? 0x200u : 0u));
    }
    const int exponent = static_cast<int>(exponentBits) - 127 + 15;
    if (exponent >= 31) {
        return static_cast<std::uint16_t>(sign | 0x7BFFu); // maior valor finito
    }
    if (exponent <= 0) {
        if (exponent < -10) {
            return static_cast<std::uint16_t>(sign);
        }
        mantissa |= 0x800000u;
        const auto shift = static_cast<std::uint32_t>(14 - exponent);
        std::uint32_t half = mantissa >> shift;
        if ((mantissa >> (shift - 1u)) & 1u) {
            ++half; // arredonda
        }
        return static_cast<std::uint16_t>(sign | half);
    }
    std::uint32_t half = (static_cast<std::uint32_t>(exponent) << 10u) | (mantissa >> 13u);
    if (mantissa & 0x1000u) {
        ++half; // arredonda (pode subir o expoente, o que está certo)
    }
    return static_cast<std::uint16_t>(sign | std::min(half, 0x7BFFu));
}

} // namespace izi::ibl
