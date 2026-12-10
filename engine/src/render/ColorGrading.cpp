#include "izi/render/ColorGrading.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace izi::grading {

namespace {

// Ponto branco no diagrama CIE xy para uma temperatura e matiz (mesma curva usada pela
// Unity, faixa útil de -100 a 100).
glm::vec3 xyToLms(float x, float y) {
    const float bigY = 1.0f;
    const float bigX = bigY * x / y;
    const float bigZ = bigY * (1.0f - x - y) / y;
    return {0.7328f * bigX + 0.4296f * bigY - 0.1624f * bigZ, -0.7036f * bigX + 1.6975f * bigY + 0.0061f * bigZ,
            0.0030f * bigX + 0.0136f * bigY + 0.9834f * bigZ};
}

float illuminantY(float x) {
    return 2.87f * x - 3.0f * x * x - 0.27509507f;
}

glm::vec3 whitePointLms(float temperature, float tint) {
    const float t1 = temperature / 65.0f;
    const float t2 = tint / 65.0f;
    const float x = 0.31271f - t1 * (t1 < 0.0f ? 0.1f : 0.05f);
    const float y = illuminantY(x) + t2 * 0.05f;
    return xyToLms(x, y);
}

// glm guarda por colunas: estas são as matrizes de linhas abaixo, transpostas.
glm::mat3 fromRows(float a, float b, float c, float d, float e, float f, float g, float h, float i) {
    return glm::mat3(a, d, g, b, e, h, c, f, i);
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

bool parseFloats(std::string_view s, float* out, int count) {
    std::istringstream in{std::string(s)};
    in.imbue(std::locale::classic());
    for (int i = 0; i < count; ++i) {
        if (!(in >> out[i])) {
            return false;
        }
    }
    std::string rest;
    return !(in >> rest);
}

} // namespace

glm::mat3 whiteBalance(float temperature, float tint) {
    const glm::mat3 linearToLms = fromRows(3.90405e-1f, 5.49941e-1f, 8.92632e-3f, 7.08416e-2f, 9.63172e-1f,
                                           1.35775e-3f, 2.31082e-2f, 1.28021e-1f, 9.36245e-1f);
    const glm::mat3 lmsToLinear = fromRows(2.85847e+0f, -1.62879e+0f, -2.48910e-2f, -2.10182e-1f, 1.15820e+0f,
                                           3.24281e-4f, -4.18120e-2f, -1.18169e-1f, 1.06867e+0f);
    // Relativo ao branco neutro da própria curva: zero dá exatamente a identidade.
    const glm::vec3 neutral = whitePointLms(0.0f, 0.0f);
    const glm::vec3 target = whitePointLms(temperature, tint);
    const glm::vec3 scale = neutral / target;
    glm::mat3 diagonal(1.0f);
    diagonal[0][0] = scale.x;
    diagonal[1][1] = scale.y;
    diagonal[2][2] = scale.z;
    const glm::mat3 m = lmsToLinear * diagonal * linearToLms;
    // As matrizes publicadas não são inversas exatas: corrige para o branco ficar branco.
    const glm::mat3 identityCheck = lmsToLinear * linearToLms;
    return m * glm::inverse(identityCheck);
}

glm::vec3 Lut3D::sample(const glm::vec3& color) const {
    if (size < 2) {
        return color;
    }
    const glm::vec3 range = glm::max(domainMax - domainMin, glm::vec3(1e-6f));
    const glm::vec3 p = glm::clamp((color - domainMin) / range, 0.0f, 1.0f) * static_cast<float>(size - 1);
    const glm::ivec3 i0 = glm::min(glm::ivec3(p), glm::ivec3(size - 2));
    const glm::vec3 t = p - glm::vec3(i0);
    const auto c = [&](int dr, int dg, int db) { return at(i0.x + dr, i0.y + dg, i0.z + db); };
    const glm::vec3 x00 = glm::mix(c(0, 0, 0), c(1, 0, 0), t.x);
    const glm::vec3 x10 = glm::mix(c(0, 1, 0), c(1, 1, 0), t.x);
    const glm::vec3 x01 = glm::mix(c(0, 0, 1), c(1, 0, 1), t.x);
    const glm::vec3 x11 = glm::mix(c(0, 1, 1), c(1, 1, 1), t.x);
    return glm::mix(glm::mix(x00, x10, t.y), glm::mix(x01, x11, t.y), t.z);
}

std::optional<Lut3D> parseCube(std::string_view text, std::string* error) {
    const auto failWith = [&](std::string message) -> std::optional<Lut3D> {
        if (error) {
            *error = std::move(message);
        }
        return std::nullopt;
    };
    Lut3D lut;
    int lineNumber = 0;
    std::size_t expected = 0;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ++lineNumber;
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const auto keyword = [&](std::string_view k) {
            return line.size() > k.size() && line.substr(0, k.size()) == k &&
                   std::isspace(static_cast<unsigned char>(line[k.size()]));
        };
        if (keyword("TITLE")) {
            continue;
        }
        if (keyword("LUT_1D_SIZE")) {
            return failWith("LUT 1D não é aceita; exporte como 3D (.cube com LUT_3D_SIZE)");
        }
        if (keyword("LUT_3D_SIZE")) {
            float size = 0.0f;
            if (!parseFloats(line.substr(11), &size, 1) || size < 2.0f || size > 128.0f ||
                size != std::floor(size)) {
                return failWith("LUT_3D_SIZE inválido na linha " + std::to_string(lineNumber));
            }
            lut.size = static_cast<int>(size);
            expected = static_cast<std::size_t>(lut.size) * static_cast<std::size_t>(lut.size) *
                       static_cast<std::size_t>(lut.size);
            lut.data.reserve(expected);
            continue;
        }
        if (keyword("DOMAIN_MIN") || keyword("DOMAIN_MAX")) {
            float v[3];
            if (!parseFloats(line.substr(10), v, 3)) {
                return failWith("domínio inválido na linha " + std::to_string(lineNumber));
            }
            (line[7] == 'M' && line[8] == 'I' ? lut.domainMin : lut.domainMax) = {v[0], v[1], v[2]};
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(line.front()))) {
            continue; // outras palavras-chave (LUT_IN_VIDEO_RANGE etc.) são ignoradas
        }
        float v[3];
        if (!parseFloats(line, v, 3)) {
            return failWith("linha " + std::to_string(lineNumber) + " não tem três números");
        }
        if (lut.size == 0) {
            return failWith("cores antes de LUT_3D_SIZE");
        }
        if (lut.data.size() >= expected) {
            return failWith("cores a mais (esperava " + std::to_string(expected) + ")");
        }
        lut.data.push_back({v[0], v[1], v[2]});
    }
    if (lut.size == 0) {
        return failWith("não é uma LUT 3D (falta LUT_3D_SIZE)");
    }
    if (lut.data.size() != expected) {
        return failWith("faltam cores: " + std::to_string(lut.data.size()) + " de " + std::to_string(expected));
    }
    return lut;
}

std::optional<Lut3D> loadCube(const std::filesystem::path& path, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error) {
            *error = "arquivo não encontrado";
        }
        return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return parseCube(buffer.str(), error);
}

Lut3D neutral(int size) {
    Lut3D lut;
    lut.size = std::clamp(size, 2, 128);
    const float scale = 1.0f / static_cast<float>(lut.size - 1);
    for (int b = 0; b < lut.size; ++b) {
        for (int g = 0; g < lut.size; ++g) {
            for (int r = 0; r < lut.size; ++r) {
                lut.data.push_back(glm::vec3(static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)) * scale);
            }
        }
    }
    return lut;
}

std::string writeCube(const Lut3D& lut, std::string_view title) {
    std::string out = "TITLE \"" + std::string(title) + "\"\n";
    out += "# Gerado pela IziEngine\n";
    out += "LUT_3D_SIZE " + std::to_string(lut.size) + "\n";
    char line[96];
    for (const glm::vec3& c : lut.data) {
        std::snprintf(line, sizeof(line), "%.6f %.6f %.6f\n", static_cast<double>(c.x), static_cast<double>(c.y),
                      static_cast<double>(c.z));
        out += line;
    }
    return out;
}

bool isLutFile(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".cube";
}

} // namespace izi::grading
