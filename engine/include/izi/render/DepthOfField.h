#pragma once

#include "izi/scene/CameraData.h"
#include "izi/world/DepthLayer.h"

#include <array>
#include <cstddef>

// Profundidade de campo pensada para 2.5D: o desfoque cresce com a distância do foco
// (como numa lente) e cada camada da cena multiplica o seu. Com o padrão, a área de jogo
// nunca desfoca e o primeiro plano e o fundo desfocam conforme a distância.

namespace izi {

struct DepthOfField {
    bool enabled = false;
    float focusDistance = 0.0f; // metros; 0 = automático (o alvo da câmera)
    float focusRange = 3.0f;    // faixa nítida em volta do foco (metros, total)
    float nearBlur = 10.0f;     // raio máximo à frente do foco (pixels numa tela de 1080 linhas)
    float farBlur = 6.0f;       // raio máximo atrás do foco (idem)
    // Multiplicador de cada camada, na ordem de DepthLayer.
    std::array<float, 4> layerBlur{1.0f, 0.0f, 1.0f, 1.0f};

    float& blurOf(DepthLayer layer) { return layerBlur[static_cast<std::size_t>(layer)]; }
    float blurOf(DepthLayer layer) const { return layerBlur[static_cast<std::size_t>(layer)]; }

    bool operator==(const DepthOfField&) const = default;
};

namespace dof {

inline constexpr float kMaxRadius = 32.0f;     // pixels de 1080p
inline constexpr float kFallbackFocus = 10.0f; // sem alvo e sem plano de jogo à vista

// Distância de foco do quadro: a escolhida; senão o centro do alvo da câmera; senão onde
// o centro da tela cruza o plano de jogo (Y = 0); senão kFallbackFocus.
float focusDistance(const DepthOfField& settings, const CameraData& camera);

// Círculo de confusão normalizado (igual ao lit.frag): negativo à frente do foco,
// positivo atrás, 0 dentro da faixa nítida; vai de -1 a 1 (1 = infinito).
float circleOfConfusion(float distance, float focus, float focusRange);

} // namespace dof
} // namespace izi
