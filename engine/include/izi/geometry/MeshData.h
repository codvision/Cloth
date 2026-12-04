#pragma once

#include "izi/geometry/Aabb.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <vector>

namespace izi {

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 tangent{1.0f, 0.0f, 0.0f, 1.0f}; // xyz: tangente, w: sinal da bitangente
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

// Calcula tangentes a partir das UVs (necessárias para normal maps).
void computeTangents(MeshData& mesh);

// Calcula normais suaves (média das faces) para malhas que não as trazem.
void computeNormals(MeshData& mesh);

} // namespace izi
