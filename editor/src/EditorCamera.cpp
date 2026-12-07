#include "EditorCamera.h"

#include <glm/common.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace izi::editor {

EditorCamera::EditorCamera() {
    resetToSideView();
}

void EditorCamera::resetToSideView(const glm::vec3& target, bool animate) {
    targetGoal_ = target;
    distanceGoal_ = kSideViewDistance;
    yawDegrees_ = 0.0f;
    pitchDegrees_ = 6.0f;
    animating_ = animate;
    if (!animate) {
        target_ = target;
        distance_ = kSideViewDistance;
    }
}

glm::vec3 EditorCamera::offsetDirection() const {
    const float yaw = glm::radians(yawDegrees_);
    const float pitch = glm::radians(pitchDegrees_);
    // Z para cima; yaw 0 = câmera em -Y (na frente da cena), olhando para +Y.
    return {std::sin(yaw) * std::cos(pitch), -std::cos(yaw) * std::cos(pitch), std::sin(pitch)};
}

void EditorCamera::orbit(glm::vec2 delta) {
    yawDegrees_ -= delta.x * 0.3f;
    pitchDegrees_ = std::clamp(pitchDegrees_ + delta.y * 0.3f, -85.0f, 85.0f);
}

void EditorCamera::pan(glm::vec2 delta, float viewportHeight) {
    animating_ = false;
    const glm::vec3 forward = -offsetDirection();
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0, 0, 1)));
    const glm::vec3 up = glm::cross(right, forward);
    // Converte pixels em metros na distância do alvo: o ponto sob o mouse acompanha o mouse.
    const float metersPerPixel = 2.0f * distance_ * std::tan(glm::radians(fovDegrees_) * 0.5f) /
                                 std::max(viewportHeight, 1.0f);
    target_ += (-right * delta.x + up * delta.y) * metersPerPixel;
}

void EditorCamera::zoom(float wheelSteps) {
    animating_ = false;
    distance_ = std::clamp(distance_ * std::pow(0.88f, wheelSteps), 1.0f, 600.0f);
}

void EditorCamera::focus(const glm::vec3& point, float radius) {
    targetGoal_ = point;
    const float halfFov = glm::radians(fovDegrees_) * 0.5f;
    distanceGoal_ = std::clamp(radius / std::sin(halfFov) * 1.2f, 3.0f, 600.0f);
    animating_ = true;
}

void EditorCamera::update(float dt) {
    if (!animating_) {
        return;
    }
    const float t = 1.0f - std::exp(-12.0f * dt);
    target_ = glm::mix(target_, targetGoal_, t);
    distance_ = glm::mix(distance_, distanceGoal_, t);
    if (glm::length(target_ - targetGoal_) < 0.001f && std::abs(distance_ - distanceGoal_) < 0.001f) {
        animating_ = false;
    }
}

glm::vec3 EditorCamera::position() const {
    return target_ + offsetDirection() * distance_;
}

glm::mat4 EditorCamera::view() const {
    return glm::lookAt(position(), target_, glm::vec3(0.0f, 0.0f, 1.0f));
}

glm::mat4 EditorCamera::gizmoProjection(float aspect) const {
    return glm::perspectiveRH_NO(glm::radians(fovDegrees_), aspect, 0.1f, 2000.0f);
}

CameraData EditorCamera::data() const {
    CameraData camera;
    camera.view = view();
    camera.position = position();
    camera.fovYRadians = glm::radians(fovDegrees_);
    camera.nearZ = 0.1f;
    camera.farZ = 2000.0f;
    return camera;
}

} // namespace izi::editor
