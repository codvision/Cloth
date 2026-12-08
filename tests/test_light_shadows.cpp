#include <izi/geometry/LightShadows.h>

#include <doctest/doctest.h>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <random>

using namespace izi;

namespace {

// Ponto do mundo -> NDC (x, y em [-1, 1], z em [0, 1] dentro do frustum).
glm::vec3 project(const glm::mat4& m, const glm::vec3& p) {
    const glm::vec4 clip = m * glm::vec4(p, 1.0f);
    return glm::vec3(clip) / clip.w;
}

// Distância em texels da borda do ladrilho (negativa = fora).
float texelsFromEdge(const glm::vec3& ndc) {
    const float edge = 1.0f - std::max(std::abs(ndc.x), std::abs(ndc.y));
    return edge * 0.5f * static_cast<float>(shadows::kTileSize);
}

} // namespace

TEST_CASE("Sombras locais: face do cubo pelo eixo dominante") {
    CHECK(shadows::cubeFace({1, 0.2f, -0.3f}) == 0);
    CHECK(shadows::cubeFace({-2, 1, 1}) == 1);
    CHECK(shadows::cubeFace({0.1f, 3, 0}) == 2);
    CHECK(shadows::cubeFace({0.1f, -3, 0}) == 3);
    CHECK(shadows::cubeFace({0, 0.5f, 4}) == 4);
    CHECK(shadows::cubeFace({0.2f, 0, -1}) == 5);
}

TEST_CASE("Sombras locais: todo ponto cai na sua face, longe da borda") {
    const glm::vec3 light{3.0f, -2.0f, 4.0f};
    const float range = 10.0f;
    const auto faces = shadows::pointMatrices(light, range);
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    std::uniform_real_distribution<float> distance(0.2f, range * 0.95f);
    int checked = 0;
    for (int i = 0; i < 2000; ++i) {
        glm::vec3 dir{unit(rng), unit(rng), unit(rng)};
        if (glm::length(dir) < 0.05f) {
            continue;
        }
        dir = glm::normalize(dir);
        const glm::vec3 point = light + dir * distance(rng);
        const glm::vec3 ndc = project(faces[static_cast<std::size_t>(shadows::cubeFace(point - light))], point);
        CHECK(texelsFromEdge(ndc) >= shadows::kBorderTexels - 0.01f);
        CHECK(ndc.z > 0.0f);
        CHECK(ndc.z < 1.0f);
        ++checked;
    }
    CHECK(checked > 1900);
}

TEST_CASE("Sombras locais: o cone do spot cabe no ladrilho") {
    const glm::vec3 light{0.0f, 0.0f, 6.0f};
    const glm::vec3 down{0.3f, 0.1f, -1.0f};
    const float outer = 35.0f;
    const glm::mat4 m = shadows::spotMatrix(light, down, outer, 12.0f);

    // O centro do cone vai para o centro do ladrilho.
    const glm::vec3 center = project(m, light + glm::normalize(down) * 5.0f);
    CHECK(center.x == doctest::Approx(0.0f).epsilon(0.001));
    CHECK(center.y == doctest::Approx(0.0f).epsilon(0.001));

    // Pontos na borda do cone, em várias direções, ficam dentro com margem.
    const glm::vec3 axis = glm::normalize(down);
    const glm::vec3 side = glm::normalize(glm::cross(axis, glm::vec3(0, 0, 1)));
    const glm::vec3 other = glm::cross(axis, side);
    const float t = std::tan(glm::radians(outer));
    for (int i = 0; i < 16; ++i) {
        const float a = static_cast<float>(i) * 0.3927f;
        const glm::vec3 dir = glm::normalize(axis + (side * std::cos(a) + other * std::sin(a)) * t);
        const glm::vec3 ndc = project(m, light + dir * 4.0f);
        CHECK(texelsFromEdge(ndc) >= shadows::kBorderTexels - 0.01f);
    }
    // Atrás da luz não está no frustum.
    const glm::vec4 behind = m * glm::vec4(light - axis * 2.0f, 1.0f);
    CHECK(behind.w < 0.0f);
}

TEST_CASE("Sombras locais: spot muito aberto é limitado") {
    CHECK(shadows::spotPaddedHalfAngle(89.0f) < glm::radians(81.0f));
    CHECK(shadows::spotPaddedHalfAngle(10.0f) > glm::radians(10.0f));
    CHECK(shadows::texelSizeAtOneMeter(glm::radians(45.0f)) == doctest::Approx(2.0f / 512.0f));
}
