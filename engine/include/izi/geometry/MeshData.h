#pragma once

#include "izi/geometry/Aabb.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace izi {

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
};

// Malha na memória da CPU, pronta para ser enviada à GPU.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; // triângulos anti-horários vistos de fora

    Aabb bounds() const {
        Aabb box;
        for (const Vertex& v : vertices) {
            box.expand(v.position);
        }
        return box;
    }
};

} // namespace izi
