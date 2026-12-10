#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Forward+ em clusters: a vista é dividida numa grade de blocos da tela × fatias de
// profundidade (exponenciais), e cada cluster guarda a lista das luzes cuja esfera de
// alcance o toca. O shader de materiais só percorre as luzes do cluster do pixel, então a
// cena pode ter centenas de luzes.

namespace izi::clusters {

struct Grid {
    int tilesX = 16;
    int tilesY = 9;
    int slices = 24;
    float nearZ = 0.1f; // profundidade (positiva, ao longo da vista) da primeira fatia
    float farZ = 400.0f;

    int count() const { return tilesX * tilesY * slices; }
    // Índice linear (igual ao lit.frag): x + y * tilesX + fatia * tilesX * tilesY.
    int index(int x, int y, int slice) const { return x + y * tilesX + slice * tilesX * tilesY; }
};

// Fatia de uma profundidade da vista (presa ao intervalo da grade).
int sliceOf(const Grid& grid, float viewDepth);
// Profundidade onde a fatia começa (slice == grid.slices dá farZ).
float sliceStart(const Grid& grid, int slice);
// Multiplicador do lit.frag: fatia = log(profundidade / near) * sliceScale(grid).
float sliceScale(const Grid& grid);

struct Sphere {
    glm::vec3 center; // no mundo
    float radius;
};

struct Result {
    std::vector<glm::uvec2> clusters; // por cluster: x = início em `indices`, y = quantidade
    std::vector<std::uint32_t> indices; // índices das luzes, cluster após cluster
    bool overflow = false;            // passou de maxIndices (as que sobraram ficaram de fora)
};

// `projection` é uma perspectiva simétrica sem deslocamento (glm::perspective).
Result build(const Grid& grid, const glm::mat4& view, const glm::mat4& projection,
             std::span<const Sphere> lights, std::size_t maxIndices);

} // namespace izi::clusters
