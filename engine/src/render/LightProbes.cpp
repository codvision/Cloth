#include "izi/render/LightProbes.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace izi::probes {

namespace {

constexpr char kMagic[4] = {'I', 'Z', 'G', 'I'};
constexpr std::uint32_t kVersion = 1;
constexpr float kPi = 3.14159265358979f;

void setError(std::string* error, std::string text) {
    if (error) {
        *error = std::move(text);
    }
}

ShL1 lerp(const ShL1& a, const ShL1& b, float t) {
    ShL1 out;
    for (std::size_t i = 0; i < 4; ++i) {
        out.c[i] = a.c[i] + (b.c[i] - a.c[i]) * t;
    }
    return out;
}

} // namespace

glm::vec3 ShL1::evaluate(const glm::vec3& n) const {
    return glm::max(c[0] + c[1] * n.y + c[2] * n.z + c[3] * n.x, glm::vec3(0.0f));
}

void ShAccumulator::add(const glm::vec3& d, const glm::vec3& radiance, float solidAngle) {
    const glm::vec3 r = radiance * solidAngle;
    l[0] += r * 0.282095f;
    l[1] += r * (0.488603f * d.y);
    l[2] += r * (0.488603f * d.z);
    l[3] += r * (0.488603f * d.x);
    weight += solidAngle;
}

ShL1 ShAccumulator::finish() const {
    ShL1 out;
    if (weight <= 0.0f) {
        return out;
    }
    // Convolução com o cosseno (Â0 = π, Â1 = 2π/3), dividida por π, com as constantes da
    // base embutidas (igual a ibl::projectIrradiance).
    const float norm = 4.0f * kPi / weight;
    out.c[0] = l[0] * (0.282095f * norm);
    for (std::size_t i = 1; i < 4; ++i) {
        out.c[i] = l[i] * (0.488603f * (2.0f / 3.0f) * norm);
    }
    return out;
}

void faceBasis(int face, glm::vec3& forward, glm::vec3& up) {
    switch (face) {
    case 0: forward = {1.0f, 0.0f, 0.0f}; up = {0.0f, 0.0f, 1.0f}; break;
    case 1: forward = {-1.0f, 0.0f, 0.0f}; up = {0.0f, 0.0f, 1.0f}; break;
    case 2: forward = {0.0f, 1.0f, 0.0f}; up = {0.0f, 0.0f, 1.0f}; break;
    case 3: forward = {0.0f, -1.0f, 0.0f}; up = {0.0f, 0.0f, 1.0f}; break;
    case 4: forward = {0.0f, 0.0f, 1.0f}; up = {0.0f, 1.0f, 0.0f}; break;
    default: forward = {0.0f, 0.0f, -1.0f}; up = {0.0f, 1.0f, 0.0f}; break;
    }
}

void addFace(ShAccumulator& accumulator, const float* rgba, int size, const glm::vec3& forward,
             const glm::vec3& up) {
    // Mesma base que glm::lookAt: x da tela = forward × up, y = up corrigido.
    const glm::vec3 right = glm::normalize(glm::cross(forward, up));
    const glm::vec3 trueUp = glm::cross(right, forward);
    const float texel = 2.0f / static_cast<float>(size);
    for (int y = 0; y < size; ++y) {
        const float v = 1.0f - (static_cast<float>(y) + 0.5f) * texel; // linha 0 = topo
        for (int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * texel - 1.0f;
            const float r2 = 1.0f + u * u + v * v;
            const float solidAngle = texel * texel / (r2 * std::sqrt(r2));
            const glm::vec3 d = glm::normalize(forward + right * u + trueUp * v);
            const float* p = rgba + (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                     static_cast<std::size_t>(x)) * 4u;
            glm::vec3 radiance{p[0], p[1], p[2]};
            if (!std::isfinite(radiance.x) || !std::isfinite(radiance.y) || !std::isfinite(radiance.z)) {
                radiance = glm::vec3(0.0f);
            }
            accumulator.add(d, glm::max(radiance, glm::vec3(0.0f)), solidAngle);
        }
    }
}

bool ProbeGrid::valid() const {
    return counts.x >= 1 && counts.y >= 1 && counts.z >= 1 && spacing > 0.0f && probes.size() == count();
}

std::size_t ProbeGrid::count() const {
    if (counts.x <= 0 || counts.y <= 0 || counts.z <= 0) {
        return 0;
    }
    return static_cast<std::size_t>(counts.x) * static_cast<std::size_t>(counts.y) * static_cast<std::size_t>(counts.z);
}

std::size_t ProbeGrid::index(int x, int y, int z) const {
    return (static_cast<std::size_t>(z) * static_cast<std::size_t>(counts.y) + static_cast<std::size_t>(y)) *
               static_cast<std::size_t>(counts.x) +
           static_cast<std::size_t>(x);
}

glm::vec3 ProbeGrid::position(int x, int y, int z) const {
    return origin + glm::vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)) * spacing;
}

glm::vec3 ProbeGrid::position(std::size_t i) const {
    const auto cx = static_cast<std::size_t>(counts.x);
    const auto cy = static_cast<std::size_t>(counts.y);
    return position(static_cast<int>(i % cx), static_cast<int>((i / cx) % cy), static_cast<int>(i / (cx * cy)));
}

ShL1 ProbeGrid::sample(const glm::vec3& point) const {
    if (!valid() || !std::isfinite(point.x + point.y + point.z)) {
        return {};
    }
    const glm::vec3 g = glm::clamp((point - origin) / spacing, glm::vec3(0.0f), glm::vec3(counts - 1));
    const glm::ivec3 i0 = glm::min(glm::ivec3(glm::floor(g)), counts - 1);
    const glm::ivec3 i1 = glm::min(i0 + 1, counts - 1);
    const glm::vec3 t = g - glm::vec3(i0);
    const auto at = [&](int x, int y, int z) { return probes[index(x, y, z)]; };
    const ShL1 x00 = lerp(at(i0.x, i0.y, i0.z), at(i1.x, i0.y, i0.z), t.x);
    const ShL1 x10 = lerp(at(i0.x, i1.y, i0.z), at(i1.x, i1.y, i0.z), t.x);
    const ShL1 x01 = lerp(at(i0.x, i0.y, i1.z), at(i1.x, i0.y, i1.z), t.x);
    const ShL1 x11 = lerp(at(i0.x, i1.y, i1.z), at(i1.x, i1.y, i1.z), t.x);
    return lerp(lerp(x00, x10, t.y), lerp(x01, x11, t.y), t.z);
}

glm::vec3 ProbeGrid::evaluate(const glm::vec3& point, const glm::vec3& normal) const {
    return sample(point).evaluate(normal);
}

glm::ivec3 countsFor(const glm::vec3& size, float spacing) {
    spacing = std::max(spacing, kMinSpacing);
    glm::ivec3 counts;
    for (int a = 0; a < 3; ++a) {
        const float cells = std::floor(std::max(size[a], 0.0f) / spacing + 0.5f);
        counts[a] = std::clamp(static_cast<int>(cells) + 1, 2, kMaxCountPerAxis);
    }
    return counts;
}

ProbeGrid gridFor(const glm::vec3& center, const glm::vec3& size, float spacing) {
    ProbeGrid grid;
    grid.spacing = std::max(spacing, kMinSpacing);
    grid.counts = countsFor(size, grid.spacing);
    grid.origin = center - glm::vec3(grid.counts - 1) * (grid.spacing * 0.5f);
    return grid;
}

bool save(const std::filesystem::path& path, const ProbeGrid& grid, std::string* error) {
    if (!grid.valid()) {
        setError(error, "grade de sondas vazia");
        return false;
    }
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        setError(error, "não foi possível gravar " + path.generic_string());
        return false;
    }
    const auto put = [&](const void* data, std::size_t bytes) {
        out.write(static_cast<const char*>(data), static_cast<std::streamsize>(bytes));
    };
    put(kMagic, sizeof(kMagic));
    put(&kVersion, sizeof(kVersion));
    const float header[4] = {grid.origin.x, grid.origin.y, grid.origin.z, grid.spacing};
    put(header, sizeof(header));
    const std::int32_t counts[3] = {grid.counts.x, grid.counts.y, grid.counts.z};
    put(counts, sizeof(counts));
    for (const ShL1& probe : grid.probes) {
        for (const glm::vec3& c : probe.c) {
            const float v[3] = {c.x, c.y, c.z};
            put(v, sizeof(v));
        }
    }
    if (!out) {
        setError(error, "erro ao gravar " + path.generic_string());
        return false;
    }
    return true;
}

std::optional<ProbeGrid> load(const std::filesystem::path& path, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        setError(error, "não foi possível abrir " + path.generic_string());
        return std::nullopt;
    }
    const auto get = [&](void* data, std::size_t bytes) {
        in.read(static_cast<char*>(data), static_cast<std::streamsize>(bytes));
        return static_cast<bool>(in);
    };
    char magic[4] = {};
    std::uint32_t version = 0;
    float header[4] = {};
    std::int32_t counts[3] = {};
    if (!get(magic, sizeof(magic)) || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0) {
        setError(error, "não é um arquivo de luz indireta (.izgi)");
        return std::nullopt;
    }
    if (!get(&version, sizeof(version)) || version != kVersion) {
        setError(error, "versão do arquivo de luz indireta não suportada");
        return std::nullopt;
    }
    if (!get(header, sizeof(header)) || !get(counts, sizeof(counts))) {
        setError(error, "arquivo de luz indireta incompleto");
        return std::nullopt;
    }
    ProbeGrid grid;
    grid.origin = {header[0], header[1], header[2]};
    grid.spacing = header[3];
    grid.counts = {counts[0], counts[1], counts[2]};
    for (int a = 0; a < 3; ++a) {
        if (grid.counts[a] < 1 || grid.counts[a] > kMaxCountPerAxis) {
            setError(error, "grade de sondas inválida");
            return std::nullopt;
        }
    }
    if (!std::isfinite(grid.origin.x + grid.origin.y + grid.origin.z)) {
        setError(error, "origem da grade de sondas inválida");
        return std::nullopt;
    }
    if (!(grid.spacing > 0.0f) || !std::isfinite(grid.spacing)) {
        setError(error, "espaçamento de sondas inválido");
        return std::nullopt;
    }
    grid.probes.resize(grid.count());
    for (ShL1& probe : grid.probes) {
        for (glm::vec3& c : probe.c) {
            float v[3] = {};
            if (!get(v, sizeof(v))) {
                setError(error, "arquivo de luz indireta incompleto");
                return std::nullopt;
            }
            c = {v[0], v[1], v[2]};
            if (!std::isfinite(c.x + c.y + c.z)) {
                c = glm::vec3(0.0f); // arquivo corrompido: NaN apagaria a luz em volta
            }
        }
    }
    return grid;
}

bool isProbeFile(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext == ".izgi";
}

} // namespace izi::probes
