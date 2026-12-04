#pragma once

#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace izi {

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
};

// Malha na memória da CPU, pronta para ser enviada à GPU.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices; // triângulos anti-horários vistos de fora
};

} // namespace izi
