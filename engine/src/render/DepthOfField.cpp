#include "izi/render/DepthOfField.h"

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>

#include <algorithm>
#include <cmath>

namespace izi::dof {

float focusDistance(const DepthOfField& settings, const CameraData& camera) {
    if (settings.focusDistance > 0.0f) {
        return settings.focusDistance;
    }
    if (camera.hasSubject) {
        const glm::vec3 center = camera.subject + glm::vec3(0.0f, 0.0f, camera.subjectHeight * 0.5f);
        return std::max(glm::length(center - camera.position), camera.nearZ);
    }
    // Direção do centro da tela: -Z da câmera (terceira linha da rotação da view).
    const glm::vec3 forward = -glm::vec3(camera.view[0][2], camera.view[1][2], camera.view[2][2]);
    if (forward.y > 1e-3f) {
        const float t = -camera.position.y / forward.y;
        if (t > camera.nearZ && t < camera.farZ) {
            return t;
        }
    }
    return kFallbackFocus;
}

float circleOfConfusion(float distance, float focus, float focusRange) {
    const float offset = distance - focus;
    const float outside = std::max(std::abs(offset) - focusRange * 0.5f, 0.0f);
    const float signedOutside = offset < 0.0f ? -outside : outside;
    return std::clamp(signedOutside / std::max(distance, 1e-3f), -1.0f, 1.0f);
}

} // namespace izi::dof
