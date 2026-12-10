#include "izi/render/TemporalAA.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>

namespace izi {

const char* antialiasingKey(Antialiasing mode) {
    switch (mode) {
    case Antialiasing::None: return "none";
    case Antialiasing::Fxaa: return "fxaa";
    case Antialiasing::Taa:  return "taa";
    }
    return "fxaa";
}

const char* antialiasingLabel(Antialiasing mode) {
    switch (mode) {
    case Antialiasing::None: return "Desligado";
    case Antialiasing::Fxaa: return "FXAA (rápido)";
    case Antialiasing::Taa:  return "Temporal (TAA)";
    }
    return "FXAA (rápido)";
}

std::optional<Antialiasing> parseAntialiasing(std::string_view key) {
    for (Antialiasing mode : {Antialiasing::None, Antialiasing::Fxaa, Antialiasing::Taa}) {
        if (key == antialiasingKey(mode)) {
            return mode;
        }
    }
    return std::nullopt;
}

namespace taa {

namespace {

float halton(std::uint32_t index, std::uint32_t base) {
    float result = 0.0f;
    float fraction = 1.0f;
    while (index > 0) {
        fraction /= static_cast<float>(base);
        result += fraction * static_cast<float>(index % base);
        index /= base;
    }
    return result;
}

} // namespace

glm::vec2 jitter(std::uint64_t frame) {
    const auto index = static_cast<std::uint32_t>(frame % kJitterSamples) + 1; // 0 daria (0, 0) sempre
    return {halton(index, 2) - 0.5f, halton(index, 3) - 0.5f};
}

glm::mat4 jitterProjection(const glm::mat4& projection, glm::vec2 pixels, glm::uvec2 size) {
    glm::mat4 out = projection;
    // A terceira coluna multiplica z, e w = -z: mexer nela desloca x/w e y/w por igual em
    // qualquer profundidade (com o sinal trocado).
    out[2][0] -= pixels.x * 2.0f / static_cast<float>(std::max(size.x, 1u));
    out[2][1] -= pixels.y * 2.0f / static_cast<float>(std::max(size.y, 1u));
    return out;
}

bool isCameraCut(const CameraData& previous, const CameraData& current) {
    if (glm::distance(previous.position, current.position) > 2.0f) {
        return true;
    }
    // Direção do centro da tela: muito diferente de um quadro para o outro = corte.
    const glm::vec3 a = -glm::vec3(previous.view[0][2], previous.view[1][2], previous.view[2][2]);
    const glm::vec3 b = -glm::vec3(current.view[0][2], current.view[1][2], current.view[2][2]);
    return glm::dot(a, b) < 0.966f; // ~15 graus
}

} // namespace taa
} // namespace izi
