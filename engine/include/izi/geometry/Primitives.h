#pragma once

#include "izi/geometry/MeshData.h"

namespace izi::primitives {

// Cubo de lado 1 centrado na origem, com normais por face.
MeshData cube();

// Esfera de diâmetro 1 centrada na origem.
MeshData sphere(int segments = 32, int rings = 16);

} // namespace izi::primitives
