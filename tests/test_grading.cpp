#include <doctest/doctest.h>

#include <izi/render/ColorGrading.h>

#include <glm/geometric.hpp>

using namespace izi;

TEST_CASE("Correção de cor: balanço de branco") {
    const glm::mat3 neutral = grading::whiteBalance(0.0f, 0.0f);
    for (int c = 0; c < 3; ++c) {
        for (int r = 0; r < 3; ++r) {
            CHECK(neutral[c][r] == doctest::Approx(c == r ? 1.0f : 0.0f).epsilon(1e-4));
        }
    }
    const glm::vec3 grey{0.5f};
    const glm::vec3 warm = grading::whiteBalance(50.0f, 0.0f) * grey;
    const glm::vec3 cold = grading::whiteBalance(-50.0f, 0.0f) * grey;
    CHECK(warm.r > warm.b + 0.05f);
    CHECK(cold.b > cold.r + 0.05f);
    const glm::vec3 magenta = grading::whiteBalance(0.0f, 60.0f) * grey;
    CHECK(magenta.g < magenta.r);
    CHECK(magenta.g < magenta.b);
    const glm::vec3 green = grading::whiteBalance(0.0f, -60.0f) * grey;
    CHECK(green.g > green.r);
}

TEST_CASE("Correção de cor: LUT .cube") {
    const auto neutral = grading::neutral(17);
    REQUIRE(neutral.data.size() == 17u * 17u * 17u);
    for (const glm::vec3& c : {glm::vec3(0.1f, 0.5f, 0.9f), glm::vec3(1.0f), glm::vec3(0.0f), glm::vec3(0.33f, 0.66f, 0.2f)}) {
        CHECK(glm::length(neutral.sample(c) - c) < 1e-5f);
    }

    // Ida e volta pelo texto.
    std::string error;
    const auto back = grading::parseCube(grading::writeCube(neutral, "Neutra"), &error);
    REQUIRE_MESSAGE(back, error);
    CHECK(back->size == 17);
    CHECK(glm::length(back->sample({0.25f, 0.5f, 0.75f}) - glm::vec3(0.25f, 0.5f, 0.75f)) < 1e-4f);

    // Uma LUT 2x2x2 que inverte as cores, com comentários e palavras desconhecidas.
    const char* invert = R"(# inverte
TITLE "Negativo"
LUT_3D_SIZE 2
LUT_IN_VIDEO_RANGE
DOMAIN_MIN 0 0 0
DOMAIN_MAX 1 1 1
1 1 1
0 1 1
1 0 1
0 0 1
1 1 0
0 1 0
1 0 0
0 0 0
)";
    const auto negative = grading::parseCube(invert, &error);
    REQUIRE_MESSAGE(negative, error);
    CHECK(glm::length(negative->sample({0.2f, 0.7f, 1.0f}) - glm::vec3(0.8f, 0.3f, 0.0f)) < 1e-5f);
    CHECK(negative->at(1, 0, 0) == glm::vec3(0, 1, 1)); // vermelho varia mais rápido

    // Domínio diferente de 0..1.
    auto wide = grading::neutral(2);
    wide.domainMax = glm::vec3(2.0f);
    CHECK(wide.sample({1.0f, 1.0f, 1.0f}).x == doctest::Approx(0.5f));

    CHECK_FALSE(grading::parseCube("LUT_1D_SIZE 4\n0 0 0\n", &error));
    CHECK(error.find("1D") != std::string::npos);
    CHECK_FALSE(grading::parseCube("LUT_3D_SIZE 2\n0 0 0\n", &error));
    CHECK(error.find("faltam") != std::string::npos);
    CHECK_FALSE(grading::parseCube("LUT_3D_SIZE 2\n0 0\n", &error));
    CHECK_FALSE(grading::parseCube("0 0 0\n", &error));
    CHECK_FALSE(grading::parseCube("LUT_3D_SIZE 1\n", &error));
    CHECK(grading::isLutFile("cores/Filme.CUBE"));
    CHECK_FALSE(grading::isLutFile("cores/filme.png"));
}
