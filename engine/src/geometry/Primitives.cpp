#include "izi/geometry/Primitives.h"
#include "izi/world/Axes.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace izi::primitives {

namespace {

std::uint32_t index(std::size_t i) {
    return static_cast<std::uint32_t>(i);
}

// Adiciona um quadrilátero (c ± u ± v), anti-horário visto do lado de `normal`.
// As primitivas são descritas com Y para cima (como no glTF) e giradas para o Z para
// cima da engine: o cilindro fica em pé no eixo Z e o plano vira o chão (XY).
void toZUp(MeshData& mesh) {
    for (Vertex& v : mesh.vertices) {
        v.position = axes::fromYUp(v.position);
        v.normal = axes::fromYUp(v.normal);
    }
}

void addQuad(MeshData& mesh, glm::vec3 c, glm::vec3 u, glm::vec3 v, glm::vec3 normal,
             glm::vec2 uvScale = {1.0f, 1.0f}) {
    const std::uint32_t base = index(mesh.vertices.size());
    mesh.vertices.push_back({c - u - v, normal, {0.0f, uvScale.y}});
    mesh.vertices.push_back({c + u - v, normal, {uvScale.x, uvScale.y}});
    mesh.vertices.push_back({c + u + v, normal, {uvScale.x, 0.0f}});
    mesh.vertices.push_back({c - u + v, normal, {0.0f, 0.0f}});
    for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
        mesh.indices.push_back(base + i);
    }
}

} // namespace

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
        addQuad(mesh, f.normal * 0.5f, f.u * 0.5f, f.v * 0.5f, f.normal);
    }
    toZUp(mesh);
    computeTangents(mesh);
    return mesh;
}

MeshData plane() {
    MeshData mesh;
    addQuad(mesh, {0, 0, 0}, {0.5f, 0, 0}, {0, 0, -0.5f}, {0, 1, 0});
    toZUp(mesh);
    computeTangents(mesh);
    return mesh;
}

MeshData sphere(int segments, int rings) {
    segments = std::clamp(segments, 3, 128);
    rings = std::clamp(rings, 2, 64);

    MeshData mesh;
    for (int r = 0; r <= rings; ++r) {
        const float fv = static_cast<float>(r) / static_cast<float>(rings);
        const float phi = glm::pi<float>() * fv;
        for (int s = 0; s <= segments; ++s) {
            const float fu = static_cast<float>(s) / static_cast<float>(segments);
            const float theta = glm::two_pi<float>() * fu;
            const glm::vec3 n{std::sin(phi) * std::cos(theta), std::cos(phi),
                              std::sin(phi) * std::sin(theta)};
            mesh.vertices.push_back({n * 0.5f, n, {fu, fv}});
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
            mesh.indices.push_back(static_cast<std::uint32_t>(i));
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
    toZUp(mesh);
    computeTangents(mesh);
    return mesh;
}

MeshData cylinder(int segments) {
    segments = std::clamp(segments, 3, 128);
    MeshData mesh;

    // Lateral: anel duplicado na costura para a UV fechar.
    for (int s = 0; s <= segments; ++s) {
        const float fu = static_cast<float>(s) / static_cast<float>(segments);
        const float theta = glm::two_pi<float>() * fu;
        const glm::vec3 n{std::cos(theta), 0.0f, -std::sin(theta)};
        mesh.vertices.push_back({n * 0.5f + glm::vec3(0, -0.5f, 0), n, {fu, 1.0f}});
        mesh.vertices.push_back({n * 0.5f + glm::vec3(0, 0.5f, 0), n, {fu, 0.0f}});
    }
    for (int s = 0; s < segments; ++s) {
        const auto b = static_cast<std::uint32_t>(s * 2);
        // n gira de +X para -Z: com (b, b+2, b+3) a face aponta para fora.
        for (std::uint32_t i : {b, b + 2, b + 3, b, b + 3, b + 1}) {
            mesh.indices.push_back(i);
        }
    }

    // Tampas.
    for (float side : {1.0f, -1.0f}) {
        const glm::vec3 n{0.0f, side, 0.0f};
        const std::uint32_t center = index(mesh.vertices.size());
        mesh.vertices.push_back({n * 0.5f, n, {0.5f, 0.5f}});
        for (int s = 0; s <= segments; ++s) {
            const float theta =
                glm::two_pi<float>() * static_cast<float>(s) / static_cast<float>(segments);
            const glm::vec2 d{std::cos(theta), -std::sin(theta)};
            mesh.vertices.push_back({glm::vec3(d.x * 0.5f, side * 0.5f, d.y * 0.5f), n,
                                     {0.5f + d.x * 0.5f, 0.5f + d.y * 0.5f}});
        }
        for (int s = 0; s < segments; ++s) {
            const std::uint32_t a = center + 1 + static_cast<std::uint32_t>(s);
            if (side > 0.0f) {
                mesh.indices.insert(mesh.indices.end(), {center, a, a + 1});
            } else {
                mesh.indices.insert(mesh.indices.end(), {center, a + 1, a});
            }
        }
    }
    toZUp(mesh);
    computeTangents(mesh);
    return mesh;
}

} // namespace izi::primitives
