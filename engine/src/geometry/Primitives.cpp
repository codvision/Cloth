#include "izi/geometry/Primitives.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace izi::primitives {

MeshData cube() {
    struct Face {
        glm::vec3 normal, u, v; // u x v == normal
    };
    static constexpr Face faces[] = {
        {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},  {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},   {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
    };

    MeshData mesh;
    mesh.vertices.reserve(24);
    mesh.indices.reserve(36);
    for (const Face& f : faces) {
        const auto base = static_cast<std::uint16_t>(mesh.vertices.size());
        const glm::vec3 c = f.normal * 0.5f;
        const glm::vec3 u = f.u * 0.5f;
        const glm::vec3 v = f.v * 0.5f;
        mesh.vertices.push_back({c - u - v, f.normal});
        mesh.vertices.push_back({c + u - v, f.normal});
        mesh.vertices.push_back({c + u + v, f.normal});
        mesh.vertices.push_back({c - u + v, f.normal});
        for (int i : {0, 1, 2, 0, 2, 3}) {
            mesh.indices.push_back(static_cast<std::uint16_t>(base + i));
        }
    }
    return mesh;
}

MeshData sphere(int segments, int rings) {
    segments = std::clamp(segments, 3, 128);
    rings = std::clamp(rings, 2, 64);

    MeshData mesh;
    for (int r = 0; r <= rings; ++r) {
        const float phi = glm::pi<float>() * static_cast<float>(r) / static_cast<float>(rings);
        for (int s = 0; s <= segments; ++s) {
            const float theta =
                glm::two_pi<float>() * static_cast<float>(s) / static_cast<float>(segments);
            const glm::vec3 n{std::sin(phi) * std::cos(theta), std::cos(phi),
                              std::sin(phi) * std::sin(theta)};
            mesh.vertices.push_back({n * 0.5f, n});
        }
    }

    auto addTriangle = [&](int a, int b, int c) {
        const glm::vec3& pa = mesh.vertices[static_cast<std::size_t>(a)].position;
        const glm::vec3& pb = mesh.vertices[static_cast<std::size_t>(b)].position;
        const glm::vec3& pc = mesh.vertices[static_cast<std::size_t>(c)].position;
        const glm::vec3 normal = glm::cross(pb - pa, pc - pa);
        if (glm::dot(normal, normal) < 1e-12f) {
            return; // triângulo degenerado nos polos
        }
        if (glm::dot(normal, pa + pb + pc) < 0.0f) {
            std::swap(b, c); // garante a ordem anti-horária vista de fora
        }
        for (int i : {a, b, c}) {
            mesh.indices.push_back(static_cast<std::uint16_t>(i));
        }
    };

    const int stride = segments + 1;
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < segments; ++s) {
            const int a = r * stride + s;
            const int b = a + stride;
            addTriangle(a, b, b + 1);
            addTriangle(a, b + 1, a + 1);
        }
    }
    return mesh;
}

} // namespace izi::primitives
