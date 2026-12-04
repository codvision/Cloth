#pragma once

#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace cloth {

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
};

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
};

// Referência leve a uma malha que já está na GPU.
struct MeshHandle {
    std::uint32_t id = UINT32_MAX;
    bool valid() const { return id != UINT32_MAX; }
};

} // namespace cloth
