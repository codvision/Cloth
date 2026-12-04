#include "cloth/render/Primitives.h"

#include <glm/geometric.hpp>

namespace cloth::primitives {

MeshData cube() {
    struct Face {
        glm::vec3 normal, u, v; // u x v == normal -> triângulos anti-horários vistos de fora
    };
    static constexpr Face faces[] = {
        {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
        {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},
        {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},
        {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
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

} // namespace cloth::primitives
