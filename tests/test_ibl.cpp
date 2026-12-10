#include <doctest/doctest.h>

#include <izi/render/EnvironmentMap.h>

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>

using namespace izi;

namespace {

constexpr float kPi = 3.14159265358979f;

bool near(const glm::vec3& a, const glm::vec3& b, float eps) {
    return glm::length(a - b) < eps;
}

} // namespace

TEST_CASE("IBL: faces do cubo seguem a convenção do hardware (ida e volta)") {
    // Eixos caem no centro da face certa.
    const glm::vec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        int face = -1;
        float u = 0.0f;
        float v = 0.0f;
        ibl::directionToFace(axes[f], face, u, v);
        CHECK(face == f);
        CHECK(u == doctest::Approx(0.5f));
        CHECK(v == doctest::Approx(0.5f));
        CHECK(near(ibl::faceDirection(f, 0.5f, 0.5f), axes[f], 1e-5f));
    }
    // Pontos aleatórios voltam ao mesmo lugar.
    for (int f = 0; f < 6; ++f) {
        for (float u : {0.1f, 0.37f, 0.9f}) {
            for (float v : {0.05f, 0.5f, 0.8f}) {
                int face = -1;
                float uu = 0.0f;
                float vv = 0.0f;
                ibl::directionToFace(ibl::faceDirection(f, u, v), face, uu, vv);
                CHECK(face == f);
                CHECK(uu == doctest::Approx(u).epsilon(1e-4));
                CHECK(vv == doctest::Approx(v).epsilon(1e-4));
            }
        }
    }
    // +X: u cresce para -Z, v cresce para -Y (tabela do OpenGL/Vulkan).
    CHECK(ibl::faceDirection(0, 1.0f, 0.5f).z < 0.0f);
    CHECK(ibl::faceDirection(0, 0.5f, 1.0f).y < 0.0f);
    // +Z: u para +X, v para -Y.
    CHECK(ibl::faceDirection(4, 1.0f, 0.5f).x > 0.0f);
    CHECK(ibl::faceDirection(4, 0.5f, 1.0f).y < 0.0f);
}

TEST_CASE("IBL: ângulos sólidos dos texels somam a esfera") {
    for (int size : {1, 4, 16}) {
        float total = 0.0f;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                total += ibl::texelSolidAngle(size, x, y);
            }
        }
        CHECK(total * 6.0f == doctest::Approx(4.0f * kPi).epsilon(1e-4));
    }
}

TEST_CASE("IBL: céu de brilho constante ilumina igual em todas as direções") {
    const glm::vec3 sky{0.3f, 0.5f, 0.9f};
    const ibl::Cube cube = ibl::cubeFrom([&](const glm::vec3&) { return sky; }, 16);
    const ibl::Irradiance irradiance = ibl::projectIrradiance(cube);
    for (const glm::vec3& n : {glm::vec3(0, 0, 1), glm::vec3(1, 0, 0), glm::vec3(0, -1, 0),
                               glm::normalize(glm::vec3(1, 2, -3))}) {
        CHECK(near(irradiance.evaluate(n), sky, 1e-3f));
    }
    const auto mips = ibl::prefilterSpecular(cube, 4, 32);
    REQUIRE(mips.size() == 4);
    CHECK(mips[1].size == 8);
    CHECK(mips[3].size == 2);
    for (const ibl::Cube& level : mips) {
        CHECK(near(level.sample(glm::normalize(glm::vec3(0.3f, -0.2f, 0.9f))), sky, 1e-3f));
    }
}

TEST_CASE("IBL: céu claro em cima e escuro embaixo") {
    // Metade de cima com brilho 1, de baixo 0: irradiância exata é 1 para cima, 0 para
    // baixo e 0,5 de lado (a ordem 2 chega perto).
    const ibl::Cube cube = ibl::cubeFrom([](const glm::vec3& d) { return glm::vec3(d.z > 0.0f ? 1.0f : 0.0f); }, 32, 2);
    const ibl::Irradiance irradiance = ibl::projectIrradiance(cube);
    CHECK(irradiance.evaluate({0, 0, 1}).x == doctest::Approx(1.0f).epsilon(0.08));
    CHECK(irradiance.evaluate({0, 0, -1}).x == doctest::Approx(0.0f).epsilon(0.08));
    CHECK(irradiance.evaluate({1, 0, 0}).x == doctest::Approx(0.5f).epsilon(0.03));

    // Reflexo liso mostra a borda; rugoso a borra.
    const auto mips = ibl::prefilterSpecular(cube, 6, 64);
    const glm::vec3 slightlyUp = glm::normalize(glm::vec3(1, 0, 0.15f));
    CHECK(mips[0].sample(slightlyUp).x > 0.95f);
    const float rough = mips[5].sample(slightlyUp).x;
    CHECK(rough < 0.9f);
    CHECK(rough > 0.4f);
    // Bem para cima continua claro mesmo rugoso.
    CHECK(mips[5].sample({0, 0, 1}).x > 0.8f);
}

TEST_CASE("IBL: céu procedural igual ao do shader e sol forte não vira ponto") {
    ibl::ProceduralSky sky;
    sky.sunScatter = 0.0f;
    CHECK(near(sky.radiance({0, 0, 1}), sky.zenith, 1e-5f));
    CHECK(near(sky.radiance({1, 0, 0}), sky.horizon, 1e-5f));
    CHECK(near(sky.radiance({0, 0, -1}), sky.ground, 1e-5f));
    sky.sunScatter = 1.0f;
    sky.towardSun = {1, 0, 0};
    CHECK(sky.radiance({1, 0, 0}).x > sky.horizon.x + 0.4f);

    ibl::BakeSettings settings;
    settings.size = 16;
    settings.levels = 4;
    settings.samples = 16;
    const ibl::Baked baked = ibl::bakeProcedural(sky, settings);
    REQUIRE(baked.specular.size() == 4);
    CHECK_FALSE(baked.panorama);
    // Para cima o céu ilumina mais que o chão para baixo (o chão é escuro por padrão).
    CHECK(baked.irradiance.evaluate({0, 0, 1}).z > baked.irradiance.evaluate({0, 0, -1}).z);
}

TEST_CASE("IBL: panorama equirretangular") {
    // Centro da imagem para +Y, direita para +X, topo para +Z.
    float u = 0.0f;
    float v = 0.0f;
    ibl::panoramaUv({0, 1, 0}, 0.0f, u, v);
    CHECK(u == doctest::Approx(0.5f));
    CHECK(v == doctest::Approx(0.5f));
    ibl::panoramaUv({1, 0, 0}, 0.0f, u, v);
    CHECK(u == doctest::Approx(0.75f));
    ibl::panoramaUv({0, 0, 1}, 0.0f, u, v);
    CHECK(v == doctest::Approx(0.0f));
    // Girar 90° traz o que estava à direita para a frente.
    ibl::panoramaUv({0, 1, 0}, glm::radians(90.0f) * -1.0f, u, v);
    CHECK(u == doctest::Approx(0.75f));

    // Arquivo .hdr (Radiance, sem compressão: largura < 8) lido como linear.
    const auto dir = std::filesystem::temp_directory_path() / "izi_test_ibl";
    std::filesystem::create_directories(dir);
    const auto path = dir / "ceu.hdr";
    {
        std::ofstream out(path, std::ios::binary);
        out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n";
        // Linha de cima: brilho 2 (mantissa 128, expoente 130 = 2^2 · 128/256); de baixo: 0,5.
        for (int i = 0; i < 4; ++i) {
            out.put(static_cast<char>(128)).put(static_cast<char>(128)).put(static_cast<char>(128)).put(static_cast<char>(130));
        }
        for (int i = 0; i < 4; ++i) {
            out.put(static_cast<char>(128)).put(static_cast<char>(128)).put(static_cast<char>(128)).put(static_cast<char>(128));
        }
    }
    std::string error;
    const auto panorama = ibl::loadPanorama(path, &error);
    REQUIRE_MESSAGE(panorama, error);
    CHECK(panorama->width == 4);
    CHECK(panorama->height == 2);
    CHECK(panorama->texel(0, 0).x == doctest::Approx(2.0f).epsilon(0.02));
    CHECK(panorama->texel(3, 1).y == doctest::Approx(0.5f).epsilon(0.02));
    CHECK(panorama->sample({0, 0, 1}).x == doctest::Approx(2.0f).epsilon(0.02));
    CHECK(panorama->sample({0, 0, -1}).x == doctest::Approx(0.5f).epsilon(0.02));

    ibl::BakeSettings settings;
    settings.size = 8;
    settings.levels = 3;
    settings.samples = 8;
    const ibl::Baked baked = ibl::bakePanorama(std::make_shared<ibl::Panorama>(*panorama), 0.0f, 2.0f, settings);
    REQUIRE(baked.panorama);
    CHECK(baked.irradiance.evaluate({0, 0, 1}).x > baked.irradiance.evaluate({0, 0, -1}).x);
    CHECK(baked.specular[0].sample({0, 0, 1}).x == doctest::Approx(4.0f).epsilon(0.05));

    CHECK_FALSE(ibl::loadPanorama(dir / "nao-existe.hdr", &error));
    CHECK_FALSE(error.empty());
    CHECK(ibl::isPanoramaFile("ceus/Por do Sol.HDR"));
    CHECK_FALSE(ibl::isPanoramaFile("modelos/caixa.glb"));
    std::filesystem::remove_all(dir);
}

TEST_CASE("IBL: meio float") {
    CHECK(ibl::toHalf(0.0f) == 0x0000);
    CHECK(ibl::toHalf(1.0f) == 0x3C00);
    CHECK(ibl::toHalf(-2.0f) == 0xC000);
    CHECK(ibl::toHalf(0.5f) == 0x3800);
    CHECK(ibl::toHalf(65504.0f) == 0x7BFF);
    CHECK(ibl::toHalf(1e9f) == 0x7BFF); // satura, sem virar infinito
    CHECK(ibl::toHalf(6.103515625e-05f) == 0x0400); // menor normal
    CHECK(ibl::toHalf(5.9604645e-08f) == 0x0001);   // menor subnormal
}
