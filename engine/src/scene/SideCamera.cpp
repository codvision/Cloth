#include "cloth/scene/SideCamera.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

namespace cloth {

namespace {
// Suavização exponencial independente de framerate.
float damp(float sharpness, float dt) {
    return 1.0f - std::exp(-sharpness * dt);
}
} // namespace

SideCamera::SideCamera(SideCameraSettings settings) : settings_(settings) {}

void SideCamera::snapTo(const glm::vec3& target) {
    focus_ = {target.x, target.y};
    lookAheadOffset_ = 0.0f;
}

void SideCamera::update(const glm::vec3& target, const glm::vec3& velocity, float dt) {
    if (std::abs(velocity.x) > 0.5f) {
        facing_ = velocity.x > 0.0f ? 1.0f : -1.0f;
    }
    const float desiredLookAhead = facing_ * settings_.lookAhead;
    lookAheadOffset_ += (desiredLookAhead - lookAheadOffset_) * damp(settings_.lookAheadSharpness, dt);

    focus_.x += (target.x + lookAheadOffset_ - focus_.x) * damp(settings_.followSharpness, dt);
    focus_.y += (target.y - focus_.y) * damp(settings_.verticalSharpness, dt);
}

CameraData SideCamera::data() const {
    const glm::vec3 eye{focus_.x, focus_.y + settings_.height, settings_.planeZ + settings_.distance};
    const glm::vec3 center{focus_.x, focus_.y + settings_.lookAtHeight, settings_.planeZ};

    CameraData camera;
    camera.view = glm::lookAt(eye, center, glm::vec3{0.0f, 1.0f, 0.0f});
    camera.position = eye;
    camera.fovYRadians = glm::radians(settings_.fovYDegrees);
    camera.nearZ = settings_.nearZ;
    camera.farZ = settings_.farZ;
    return camera;
}

} // namespace cloth
