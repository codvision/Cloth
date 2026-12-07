#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

// Convenção de coordenadas da IziEngine (destra, 1 unidade = 1 metro):
//   +X = lateral (direita na vista padrão)
//   +Y = profundidade (para dentro da cena, longe da câmera)
//   +Z = altura (para cima)
// É a convenção do Blender. A câmera padrão fica em -Y olhando para +Y.
//
// O glTF (e as cenas da IziEngine até o formato 1) usam Y para cima. A conversão é uma
// rotação de +90° em X: (x, y, z) -> (x, -z, y). A profundidade "para a câmera" (+Z do
// glTF) vira -Y.

namespace izi::axes {

inline constexpr glm::vec3 kRight{1.0f, 0.0f, 0.0f};
inline constexpr glm::vec3 kForward{0.0f, 1.0f, 0.0f}; // profundidade
inline constexpr glm::vec3 kUp{0.0f, 0.0f, 1.0f};

// Ponto ou direção do mundo Y para cima para o Z para cima.
inline glm::vec3 fromYUp(const glm::vec3& v) {
    return {v.x, -v.z, v.y};
}

// A mesma rotação como matriz (colunas: para onde vão X, Y e Z).
inline glm::mat4 yUpToZUp() {
    return glm::mat4(1.0f, 0.0f, 0.0f, 0.0f,  // X -> X
                     0.0f, 0.0f, 1.0f, 0.0f,  // Y -> Z
                     0.0f, -1.0f, 0.0f, 0.0f, // Z -> -Y
                     0.0f, 0.0f, 0.0f, 1.0f);
}

} // namespace izi::axes
