#pragma once

#include "izi/geometry/MeshData.h"

#include <string_view>

namespace izi::primitives {

// Cubo de lado 1 centrado na origem, com normais por face.
MeshData cube();

// Esfera de diâmetro 1 centrada na origem.
MeshData sphere(int segments = 32, int rings = 16);

// Plano 1x1 no XY (chão), virado para +Z.
MeshData plane();

// Cilindro de diâmetro 1 e altura 1 (em pé no eixo Z), centrado na origem.
MeshData cylinder(int segments = 32);

// Nomes das primitivas embutidas ("cube", "sphere", "plane", "cylinder").
inline constexpr std::string_view kBuiltinNames[] = {"cube", "sphere", "plane", "cylinder"};

} // namespace izi::primitives
