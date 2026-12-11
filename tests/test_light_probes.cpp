#include <doctest/doctest.h>

#include <izi/render/LightProbes.h>

#include <glm/geometric.hpp>

#include <filesystem>
#include <limits>
#include <functional>
#include <vector>

using namespace izi;

namespace {

// As 6 faces de uma sonda com o brilho de cada direção, do jeito que o renderer captura.
probes::ShL1 captureFrom(const std::function<glm::vec3(const glm::vec3&)>& radiance, int size = 32) {
    probes::ShAccumulator acc;
    std::vector<float> pixels(static_cast<std::size_t>(size * size * 4));
    for (int face = 0; face < 6; ++face) {
        glm::vec3 forward;
        glm::vec3 up;
        probes::faceBasis(face, forward, up);
        const glm::vec3 right = glm::normalize(glm::cross(forward, up));
        const glm::vec3 trueUp = glm::cross(right, forward);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
                const float v = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f;
                const glm::vec3 c = radiance(glm::normalize(forward + right * u + trueUp * v));
                float* p = &pixels[static_cast<std::size_t>((y * size + x) * 4)];
                p[0] = c.x;
                p[1] = c.y;
                p[2] = c.z;
                p[3] = 1.0f;
            }
        }
        probes::addFace(acc, pixels.data(), size, forward, up);
    }
    return acc.finish();
}

} // namespace

TEST_CASE("sondas: céu uniforme devolve o próprio brilho") {
    const probes::ShL1 sh = captureFrom([](const glm::vec3&) { return glm::vec3(0.5f, 1.0f, 2.0f); });
    for (const glm::vec3 n : {glm::vec3(1, 0, 0), glm::vec3(0, 0, 1), glm::vec3(0, -1, 0)}) {
        const glm::vec3 e = sh.evaluate(n);
        CHECK(e.x == doctest::Approx(0.5f).epsilon(0.01));
        CHECK(e.y == doctest::Approx(1.0f).epsilon(0.01));
        CHECK(e.z == doctest::Approx(2.0f).epsilon(0.01));
    }
}

TEST_CASE("sondas: gradiente linear vira 2/3 na irradiância") {
    // L(d) = 1 + 0.5·d.z  =>  E(n)/π = 1 + (2/3)·0.5·n.z (exato na ordem 1).
    const probes::ShL1 sh = captureFrom([](const glm::vec3& d) { return glm::vec3(1.0f + 0.5f * d.z); });
    CHECK(sh.evaluate({0, 0, 1}).x == doctest::Approx(1.0f + 1.0f / 3.0f).epsilon(0.01));
    CHECK(sh.evaluate({0, 0, -1}).x == doctest::Approx(1.0f - 1.0f / 3.0f).epsilon(0.01));
    CHECK(sh.evaluate({1, 0, 0}).x == doctest::Approx(1.0f).epsilon(0.01));
    // Mesma coisa em X e em Y (as faces estão orientadas certo).
    const probes::ShL1 shx = captureFrom([](const glm::vec3& d) { return glm::vec3(1.0f + 0.5f * d.x); });
    CHECK(shx.evaluate({1, 0, 0}).x == doctest::Approx(1.0f + 1.0f / 3.0f).epsilon(0.01));
    const probes::ShL1 shy = captureFrom([](const glm::vec3& d) { return glm::vec3(1.0f - 0.5f * d.y); });
    CHECK(shy.evaluate({0, -1, 0}).x == doctest::Approx(1.0f + 1.0f / 3.0f).epsilon(0.01));
}

TEST_CASE("sondas: grade, interpolação e arquivo") {
    probes::ProbeGrid grid = probes::gridFor({0, 0, 2}, {8, 4, 4}, 2.0f);
    CHECK(grid.counts == glm::ivec3(5, 3, 3));
    CHECK(grid.origin.x == doctest::Approx(-4.0f));
    CHECK(grid.origin.z == doctest::Approx(0.0f));
    grid.probes.resize(grid.count());
    for (std::size_t i = 0; i < grid.count(); ++i) {
        grid.probes[i].c[0] = glm::vec3(grid.position(i).x); // brilho cresce com X
    }
    CHECK(grid.valid());
    CHECK(grid.position(grid.index(2, 1, 1)).x == doctest::Approx(0.0f));
    // Entre duas sondas: a média; fora da grade: a borda.
    CHECK(grid.evaluate({1.0f, 0.3f, 1.7f}, {0, 0, 1}).x == doctest::Approx(1.0f));
    CHECK(grid.evaluate({-30.0f, 0.0f, 0.0f}, {0, 0, 1}).x == doctest::Approx(0.0f)); // -4 vira 0 (nunca negativo)
    CHECK(grid.evaluate({30.0f, 0.0f, 0.0f}, {0, 0, 1}).x == doctest::Approx(4.0f));

    const auto path = std::filesystem::temp_directory_path() / "izi_test_probes.izgi";
    REQUIRE(probes::save(path, grid));
    std::string error;
    const auto loaded = probes::load(path, &error);
    REQUIRE(loaded);
    CHECK(loaded->counts == grid.counts);
    CHECK(loaded->spacing == grid.spacing);
    CHECK(loaded->probes == grid.probes);
    CHECK(probes::isProbeFile(path));
    std::filesystem::remove(path);
    CHECK_FALSE(probes::load(path, &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("sondas: quantidade mínima e máxima por eixo") {
    CHECK(probes::countsFor({0, 0, 0}, 2.0f) == glm::ivec3(2));
    CHECK(probes::countsFor({1000, 1, 1}, 1.0f).x == probes::kMaxCountPerAxis);
}

TEST_CASE("sondas: arquivo com NaN é recusado ou limpo") {
    probes::ProbeGrid grid = probes::gridFor(glm::vec3(0.0f), glm::vec3(4.0f), 2.0f);
    grid.probes.resize(grid.count());
    for (auto& probe : grid.probes) {
        probe.c[0] = glm::vec3(1.0f);
    }
    grid.probes[1].c[0] = glm::vec3(std::numeric_limits<float>::quiet_NaN());
    const auto path = std::filesystem::temp_directory_path() / "izi_test_nan.izgi";
    REQUIRE(probes::save(path, grid));
    const auto loaded = probes::load(path);
    REQUIRE(loaded);
    CHECK(loaded->probes[1].c[0] == glm::vec3(0.0f)); // o NaN não chega à GPU
    CHECK(loaded->probes[0].c[0] == glm::vec3(1.0f));
    // Ponto NaN não vira índice fora da grade.
    const probes::ShL1 s = loaded->sample(glm::vec3(std::numeric_limits<float>::quiet_NaN()));
    CHECK(s.c[0] == glm::vec3(0.0f));

    grid.origin.x = std::numeric_limits<float>::infinity();
    REQUIRE(probes::save(path, grid));
    CHECK_FALSE(probes::load(path));
    std::error_code ec;
    std::filesystem::remove(path, ec);
}
