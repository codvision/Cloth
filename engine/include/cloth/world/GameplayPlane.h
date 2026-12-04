#pragma once

#include <glm/vec3.hpp>

#include <cstdint>

// Convenção de coordenadas da engine (destra, Y para cima):
//   +X = direita na tela, +Y = cima, +Z = em direção à câmera.
//   O plano de jogo fica em z = 0; a câmera lateral fica em +Z olhando para -Z.
//   Tudo com z < 0 é fundo, z > 0 (entre plano e câmera) é primeiro plano.

namespace cloth {

// Camada de profundidade de um objeto. Define o papel dele na cena:
// só o Gameplay colide com o jogador; as outras são cenário 3D.
enum class DepthLayer : std::uint8_t {
    Foreground, // entre a câmera e o plano de jogo (silhuetas, colunas, folhagem)
    Gameplay,   // onde o jogador e os objetos interativos vivem
    Background, // cenário próximo atrás do plano
    Far,        // horizonte, montanhas, céu
};

// O plano 2D onde a jogabilidade acontece dentro do mundo 3D.
struct GameplayPlane {
    float z = 0.0f;

    glm::vec3 project(glm::vec3 point) const {
        point.z = z;
        return point;
    }
};

} // namespace cloth
