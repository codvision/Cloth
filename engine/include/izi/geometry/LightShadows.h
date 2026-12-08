#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <array>

// Projeções das sombras das luzes locais. Todas as sombras ficam num único atlas de
// profundidade dividido em ladrilhos iguais: um spot usa um ladrilho (perspectiva no
// cone), uma luz pontual usa seis (as faces de um cubo, uma por eixo).
//
// Cada frustum é um pouco mais aberto que o necessário: assim um ponto dentro do cone
// (ou da face escolhida pelo eixo dominante) fica sempre a alguns texels da borda do
// ladrilho, e o filtro da sombra não lê o ladrilho vizinho.
namespace izi::shadows {

inline constexpr int kAtlasSize = 4096;
inline constexpr int kTileSize = 512;
inline constexpr int kTilesPerRow = kAtlasSize / kTileSize;
inline constexpr int kMaxTiles = kTilesPerRow * kTilesPerRow; // igual a MAX_SHADOW_TILES em lit.frag
inline constexpr int kBorderTexels = 3;
inline constexpr float kNear = 0.05f;          // metros: o que estiver mais perto da luz não faz sombra
inline constexpr float kMaxSpotHalfAngle = 80.0f; // graus: além disso a sombra cobre só o centro

// Meia-abertura com a margem de `border` texels num ladrilho de `tileSize` texels.
float paddedHalfAngle(float halfAngleRadians, int tileSize = kTileSize, int border = kBorderTexels);

// Tamanho de um texel a 1 m da luz (o deslocamento contra "acne" cresce com a distância).
float texelSizeAtOneMeter(float paddedHalfAngleRadians, int tileSize = kTileSize);

// Mundo -> clip do spot. `direction` é para onde o cone aponta.
glm::mat4 spotMatrix(const glm::vec3& position, const glm::vec3& direction, float outerAngleDegrees,
                     float range);
// Meia-abertura (com margem) usada por spotMatrix.
float spotPaddedHalfAngle(float outerAngleDegrees);

// Mundo -> clip de cada face: +X, -X, +Y, -Y, +Z, -Z.
std::array<glm::mat4, 6> pointMatrices(const glm::vec3& position, float range);

// Face do cubo que um ponto usa (eixo dominante de ponto - luz), na mesma ordem.
int cubeFace(const glm::vec3& fromLight);

} // namespace izi::shadows
