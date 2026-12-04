#pragma once

#include <glm/vec3.hpp>

namespace izi {

// O plano 2D onde a jogabilidade acontece dentro do mundo 3D.
struct GameplayPlane {
    float z = 0.0f;

    glm::vec3 project(glm::vec3 point) const {
        point.z = z;
        return point;
    }
};

} // namespace izi
