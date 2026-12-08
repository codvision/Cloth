#include "izi/geometry/LightShadows.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace izi::shadows {

float paddedHalfAngle(float halfAngleRadians, int tileSize, int border) {
    const float size = static_cast<float>(tileSize);
    const float usable = std::max(size - 2.0f * static_cast<float>(border), 1.0f);
    return std::atan(std::tan(halfAngleRadians) * size / usable);
}

float texelSizeAtOneMeter(float paddedHalfAngleRadians, int tileSize) {
    return 2.0f * std::tan(paddedHalfAngleRadians) / static_cast<float>(tileSize);
}

float spotPaddedHalfAngle(float outerAngleDegrees) {
    const float half = glm::radians(std::clamp(outerAngleDegrees, 1.0f, kMaxSpotHalfAngle));
    return paddedHalfAngle(half);
}

namespace {

glm::vec3 upFor(const glm::vec3& forward) {
    return std::abs(forward.z) > 0.99f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
}

} // namespace

glm::mat4 spotMatrix(const glm::vec3& position, const glm::vec3& direction, float outerAngleDegrees,
                     float range) {
    const float length = glm::length(direction);
    const glm::vec3 forward = length > 1e-5f ? direction / length : glm::vec3(0.0f, 0.0f, -1.0f);
    const float half = spotPaddedHalfAngle(outerAngleDegrees);
    const glm::mat4 view = glm::lookAt(position, position + forward, upFor(forward));
    const glm::mat4 projection = glm::perspective(2.0f * half, 1.0f, kNear, std::max(range, kNear * 2.0f));
    return projection * view;
}

std::array<glm::mat4, 6> pointMatrices(const glm::vec3& position, float range) {
    static const glm::vec3 kAxes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const float half = paddedHalfAngle(glm::radians(45.0f));
    const glm::mat4 projection = glm::perspective(2.0f * half, 1.0f, kNear, std::max(range, kNear * 2.0f));
    std::array<glm::mat4, 6> matrices{};
    for (int i = 0; i < 6; ++i) {
        const glm::vec3 axis = kAxes[i];
        matrices[static_cast<std::size_t>(i)] = projection * glm::lookAt(position, position + axis, upFor(axis));
    }
    return matrices;
}

int cubeFace(const glm::vec3& d) {
    const glm::vec3 a = glm::abs(d);
    if (a.x >= a.y && a.x >= a.z) {
        return d.x >= 0.0f ? 0 : 1;
    }
    if (a.y >= a.z) {
        return d.y >= 0.0f ? 2 : 3;
    }
    return d.z >= 0.0f ? 4 : 5;
}

} // namespace izi::shadows
