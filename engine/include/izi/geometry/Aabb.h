#pragma once

#include <glm/common.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <limits>

namespace izi {

// Caixa alinhada aos eixos. Uma caixa "vazia" tem min > max.
struct Aabb {
    glm::vec3 min{std::numeric_limits<float>::max()};
    glm::vec3 max{std::numeric_limits<float>::lowest()};

    bool empty() const { return min.x > max.x; }
    glm::vec3 center() const { return (min + max) * 0.5f; }
    glm::vec3 extents() const { return (max - min) * 0.5f; }

    bool contains(const glm::vec3& p) const {
        return p.x >= min.x && p.y >= min.y && p.z >= min.z && p.x <= max.x && p.y <= max.y && p.z <= max.z;
    }
    bool intersects(const Aabb& other) const {
        return !empty() && !other.empty() && min.x <= other.max.x && max.x >= other.min.x &&
               min.y <= other.max.y && max.y >= other.min.y && min.z <= other.max.z && max.z >= other.min.z;
    }

    void expand(const glm::vec3& p) {
        min = glm::min(min, p);
        max = glm::max(max, p);
    }
    void expand(const Aabb& other) {
        if (!other.empty()) {
            expand(other.min);
            expand(other.max);
        }
    }

    // Caixa que envolve esta depois de transformada (rotação, escala, translação).
    Aabb transformed(const glm::mat4& m) const {
        if (empty()) {
            return *this;
        }
        const glm::vec3 c = glm::vec3(m * glm::vec4(center(), 1.0f));
        const glm::vec3 e = extents();
        const glm::vec3 r{
            glm::abs(m[0][0]) * e.x + glm::abs(m[1][0]) * e.y + glm::abs(m[2][0]) * e.z,
            glm::abs(m[0][1]) * e.x + glm::abs(m[1][1]) * e.y + glm::abs(m[2][1]) * e.z,
            glm::abs(m[0][2]) * e.x + glm::abs(m[1][2]) * e.y + glm::abs(m[2][2]) * e.z,
        };
        return {c - r, c + r};
    }
};

} // namespace izi
