#pragma once

#include "izi/geometry/Aabb.h"

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

#include <array>

namespace izi {

// Os 6 planos de uma matriz de projeção*vista (profundidade 0..1), apontando para dentro.
struct Frustum {
    std::array<glm::vec4, 6> planes{};

    static Frustum fromMatrix(const glm::mat4& m) {
        const glm::vec4 r0{m[0][0], m[1][0], m[2][0], m[3][0]};
        const glm::vec4 r1{m[0][1], m[1][1], m[2][1], m[3][1]};
        const glm::vec4 r2{m[0][2], m[1][2], m[2][2], m[3][2]};
        const glm::vec4 r3{m[0][3], m[1][3], m[2][3], m[3][3]};
        Frustum f;
        f.planes = {r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2, r3 - r2};
        for (glm::vec4& p : f.planes) {
            p /= glm::length(glm::vec3(p));
        }
        return f;
    }

    // Conservador: pode dizer "visível" para caixas perto dos cantos, nunca o contrário.
    bool intersects(const Aabb& box) const {
        if (box.empty()) {
            return false;
        }
        const glm::vec3 c = box.center();
        const glm::vec3 e = box.extents();
        for (const glm::vec4& p : planes) {
            const glm::vec3 n{p};
            if (glm::dot(n, c) + glm::dot(glm::abs(n), e) + p.w < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

} // namespace izi
