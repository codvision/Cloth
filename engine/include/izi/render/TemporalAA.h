#pragma once

#include "izi/scene/CameraData.h"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>
#include <string_view>

// Antisserrilhado da imagem final. O temporal (TAA) desloca a câmera menos de um pixel a
// cada quadro e acumula os quadros, seguindo cada ponto pelo movimento da câmera e dos
// objetos: suaviza bordas, brilhos finos e sombras serrilhadas melhor que o FXAA.

namespace izi {

enum class Antialiasing : std::uint8_t {
    None,
    Fxaa, // por imagem: rápido, suaviza só bordas
    Taa,  // temporal: acumula quadros
};

const char* antialiasingKey(Antialiasing mode);   // nome estável usado nos arquivos
const char* antialiasingLabel(Antialiasing mode); // nome para a interface
std::optional<Antialiasing> parseAntialiasing(std::string_view key);

namespace taa {

inline constexpr int kJitterSamples = 8;

// Deslocamento do quadro em pixels, entre -0.5 e 0.5 (sequência de Halton 2, 3).
glm::vec2 jitter(std::uint64_t frame);

// A projeção deslocada por `pixels` numa imagem de `size` pixels.
glm::mat4 jitterProjection(const glm::mat4& projection, glm::vec2 pixels, glm::uvec2 size);

// Corte de câmera (teleporte ou troca brusca de tomada): o histórico não serve mais.
bool isCameraCut(const CameraData& previous, const CameraData& current);

} // namespace taa
} // namespace izi
