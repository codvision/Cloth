#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

namespace cloth {

// O que o renderer precisa saber da câmera. A projeção é montada pelo
// renderer, porque só ele conhece o tamanho real do swapchain.
struct CameraData {
    glm::mat4 view{1.0f};
    glm::vec3 position{0.0f};
    float fovYRadians = 0.7f;
    float nearZ = 0.1f;
    float farZ = 400.0f;
};

} // namespace cloth
