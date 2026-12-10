#include <doctest/doctest.h>

#include <izi/render/LightClusters.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <random>

using namespace izi;

namespace {

// Cluster de um ponto do mundo, do jeito do lit.frag.
int clusterOf(const clusters::Grid& grid, const glm::mat4& view, const glm::mat4& projection, glm::vec3 p) {
    const glm::vec4 v = view * glm::vec4(p, 1.0f);
    const glm::vec4 clip = projection * v;
    const glm::vec2 ndc = glm::vec2(clip) / clip.w;
    if (clip.w <= 0.0f || std::abs(ndc.x) >= 1.0f || std::abs(ndc.y) >= 1.0f) {
        return -1;
    }
    const int x = std::clamp(static_cast<int>((ndc.x * 0.5f + 0.5f) * grid.tilesX), 0, grid.tilesX - 1);
    const int y = std::clamp(static_cast<int>((0.5f - ndc.y * 0.5f) * grid.tilesY), 0, grid.tilesY - 1);
    return grid.index(x, y, clusters::sliceOf(grid, -v.z));
}

bool contains(const clusters::Result& r, int cluster, std::uint32_t light) {
    const glm::uvec2 range = r.clusters[static_cast<std::size_t>(cluster)];
    const auto begin = r.indices.begin() + range.x;
    return std::find(begin, begin + range.y, light) != begin + range.y;
}

} // namespace

TEST_CASE("Clusters: fatias de profundidade") {
    clusters::Grid grid;
    CHECK(clusters::sliceOf(grid, 0.01f) == 0);
    CHECK(clusters::sliceOf(grid, 1e6f) == grid.slices - 1);
    CHECK(clusters::sliceStart(grid, 0) == doctest::Approx(grid.nearZ));
    CHECK(clusters::sliceStart(grid, grid.slices) == doctest::Approx(grid.farZ));
    for (int k = 0; k < grid.slices; ++k) {
        const float middle = 0.5f * (clusters::sliceStart(grid, k) + clusters::sliceStart(grid, k + 1));
        CHECK(clusters::sliceOf(grid, middle) == k);
    }
}

TEST_CASE("Clusters: toda luz aparece nos clusters que ilumina") {
    clusters::Grid grid;
    const glm::vec3 eye{2.0f, -14.0f, 3.0f};
    const glm::mat4 view = glm::lookAt(eye, glm::vec3(0.0f, 0.0f, 1.5f), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::mat4 projection = glm::perspective(0.8f, 16.0f / 9.0f, grid.nearZ, grid.farZ);

    std::mt19937 rng(7);
    std::uniform_real_distribution<float> spread(-12.0f, 12.0f);
    std::uniform_real_distribution<float> radius(0.5f, 6.0f);
    std::vector<clusters::Sphere> lights;
    for (int i = 0; i < 60; ++i) {
        lights.push_back({glm::vec3(spread(rng), spread(rng) * 0.8f, spread(rng) * 0.3f + 2.0f), radius(rng)});
    }
    const clusters::Result result = clusters::build(grid, view, projection, lights, 1u << 20);
    CHECK_FALSE(result.overflow);
    REQUIRE(result.clusters.size() == static_cast<std::size_t>(grid.count()));

    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    int checked = 0;
    for (std::uint32_t l = 0; l < lights.size(); ++l) {
        for (int s = 0; s < 200; ++s) {
            glm::vec3 offset{unit(rng), unit(rng), unit(rng)};
            if (glm::dot(offset, offset) > 1.0f) {
                continue;
            }
            const glm::vec3 p = lights[l].center + offset * lights[l].radius * 0.999f;
            const int cluster = clusterOf(grid, view, projection, p);
            if (cluster < 0) {
                continue;
            }
            CHECK(contains(result, cluster, l));
            ++checked;
        }
    }
    CHECK(checked > 1000);

    // E não é "todas as luzes em todo lugar": em média, bem menos que o total.
    std::size_t used = 0;
    std::size_t sum = 0;
    for (const glm::uvec2 c : result.clusters) {
        if (c.y > 0) {
            ++used;
            sum += c.y;
        }
    }
    REQUIRE(used > 0);
    CHECK(static_cast<float>(sum) / static_cast<float>(used) < 20.0f);
}

TEST_CASE("Clusters: luz atrás da câmera e limite de índices") {
    clusters::Grid grid;
    const glm::mat4 view = glm::lookAt(glm::vec3(0.0f, -10.0f, 2.0f), glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::mat4 projection = glm::perspective(0.8f, 16.0f / 9.0f, grid.nearZ, grid.farZ);
    const std::vector<clusters::Sphere> behind{{glm::vec3(0.0f, -20.0f, 2.0f), 3.0f}};
    const clusters::Result none = clusters::build(grid, view, projection, behind, 1000);
    CHECK(none.indices.empty());

    const std::vector<clusters::Sphere> big{{glm::vec3(0.0f, 0.0f, 2.0f), 50.0f}};
    const clusters::Result capped = clusters::build(grid, view, projection, big, 100);
    CHECK(capped.overflow);
    CHECK(capped.indices.size() == 100);
}
