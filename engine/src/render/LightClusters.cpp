#include "izi/render/LightClusters.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace izi::clusters {

float sliceScale(const Grid& grid) {
    return static_cast<float>(grid.slices) / std::log(std::max(grid.farZ / grid.nearZ, 1.0001f));
}

int sliceOf(const Grid& grid, float viewDepth) {
    if (!(viewDepth > grid.nearZ)) { // também NaN
        return 0;
    }
    if (!std::isfinite(viewDepth)) {
        return grid.slices - 1;
    }
    const int slice = static_cast<int>(std::floor(std::log(viewDepth / grid.nearZ) * sliceScale(grid)));
    return std::clamp(slice, 0, grid.slices - 1);
}

float sliceStart(const Grid& grid, int slice) {
    return grid.nearZ * std::pow(grid.farZ / grid.nearZ, static_cast<float>(slice) / static_cast<float>(grid.slices));
}

Result build(const Grid& grid, const glm::mat4& view, const glm::mat4& projection,
             std::span<const Sphere> lights, std::size_t maxIndices) {
    Result result;
    const auto total = static_cast<std::size_t>(grid.count());
    result.clusters.assign(total, glm::uvec2(0u));
    std::vector<std::vector<std::uint32_t>> lists(total);

    // Na vista: x_vista = ndc_x * profundidade / P[0][0] (idem y). Linha 0 da tela é o topo (ndc y = 1).
    const float sx = 1.0f / projection[0][0];
    const float sy = 1.0f / projection[1][1];
    const auto ndcX = [&](int tile) { return -1.0f + 2.0f * static_cast<float>(tile) / static_cast<float>(grid.tilesX); };
    const auto ndcY = [&](int tile) { return 1.0f - 2.0f * static_cast<float>(tile) / static_cast<float>(grid.tilesY); };

    for (std::size_t l = 0; l < lights.size(); ++l) {
        const glm::vec3 c = glm::vec3(view * glm::vec4(lights[l].center, 1.0f));
        const float r = lights[l].radius;
        const float depth = -c.z;
        if (!std::isfinite(c.x + c.y + c.z + r)) {
            continue;
        }
        if (depth + r < grid.nearZ || depth - r > grid.farZ) {
            continue;
        }
        const int first = sliceOf(grid, depth - r);
        const int last = sliceOf(grid, depth + r);
        for (int k = first; k <= last; ++k) {
            const float zn = sliceStart(grid, k);
            const float zf = sliceStart(grid, k + 1);
            for (int y = 0; y < grid.tilesY; ++y) {
                // Extremos de y do bloco entre as duas profundidades (caixa da vista).
                const float top = ndcY(y) * sy;
                const float bottom = ndcY(y + 1) * sy;
                const float yMin = std::min({bottom * zn, bottom * zf});
                const float yMax = std::max({top * zn, top * zf});
                const float dy = c.y < yMin ? yMin - c.y : (c.y > yMax ? c.y - yMax : 0.0f);
                if (dy > r) {
                    continue;
                }
                for (int x = 0; x < grid.tilesX; ++x) {
                    const float left = ndcX(x) * sx;
                    const float right = ndcX(x + 1) * sx;
                    const float xMin = std::min({left * zn, left * zf});
                    const float xMax = std::max({right * zn, right * zf});
                    const float dx = c.x < xMin ? xMin - c.x : (c.x > xMax ? c.x - xMax : 0.0f);
                    const float dz = depth < zn ? zn - depth : (depth > zf ? depth - zf : 0.0f);
                    if (dx * dx + dy * dy + dz * dz <= r * r) {
                        lists[static_cast<std::size_t>(grid.index(x, y, k))].push_back(static_cast<std::uint32_t>(l));
                    }
                }
            }
        }
    }

    for (std::size_t i = 0; i < total; ++i) {
        const std::size_t room = maxIndices - result.indices.size();
        const std::size_t take = std::min(lists[i].size(), room);
        if (take < lists[i].size()) {
            result.overflow = true;
        }
        result.clusters[i] = glm::uvec2(static_cast<std::uint32_t>(result.indices.size()), static_cast<std::uint32_t>(take));
        result.indices.insert(result.indices.end(), lists[i].begin(), lists[i].begin() + static_cast<std::ptrdiff_t>(take));
    }
    return result;
}

} // namespace izi::clusters
