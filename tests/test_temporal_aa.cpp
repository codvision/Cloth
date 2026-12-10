#include <doctest/doctest.h>

#include <izi/render/TemporalAA.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>

#include <glm/gtc/matrix_transform.hpp>

#include <set>
#include <utility>

using namespace izi;

TEST_CASE("TAA: deslocamento por quadro") {
    glm::vec2 sum{0.0f};
    std::set<std::pair<float, float>> distinct;
    for (std::uint64_t frame = 0; frame < taa::kJitterSamples; ++frame) {
        const glm::vec2 j = taa::jitter(frame);
        CHECK(j.x >= -0.5f);
        CHECK(j.x <= 0.5f);
        CHECK(j.y >= -0.5f);
        CHECK(j.y <= 0.5f);
        sum += j;
        distinct.insert({j.x, j.y});
    }
    CHECK(distinct.size() == static_cast<std::size_t>(taa::kJitterSamples)); // nenhum repetido
    CHECK(std::abs(sum.x / taa::kJitterSamples) < 0.1f);                    // em volta do centro
    CHECK(std::abs(sum.y / taa::kJitterSamples) < 0.1f);
    CHECK(taa::jitter(3) == taa::jitter(3 + taa::kJitterSamples)); // repete o ciclo
}

TEST_CASE("TAA: projeção deslocada anda o número certo de pixels") {
    const glm::uvec2 size{1920, 1080};
    const glm::mat4 projection = glm::perspective(0.8f, 1920.0f / 1080.0f, 0.1f, 100.0f);
    const glm::mat4 shifted = taa::jitterProjection(projection, {0.5f, -0.25f}, size);
    for (float depth : {-1.0f, -10.0f, -60.0f}) {
        const glm::vec4 point{0.3f, -0.2f, depth, 1.0f};
        const glm::vec4 a = projection * point;
        const glm::vec4 b = shifted * point;
        const glm::vec2 pixels = (glm::vec2(b) / b.w - glm::vec2(a) / a.w) * 0.5f * glm::vec2(size);
        CHECK(pixels.x == doctest::Approx(0.5f).epsilon(1e-3));
        CHECK(pixels.y == doctest::Approx(-0.25f).epsilon(1e-3));
    }
}

TEST_CASE("TAA: corte de câmera") {
    CameraData a;
    a.position = {0.0f, -10.0f, 2.0f};
    a.view = glm::lookAt(a.position, glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    CameraData b = a;
    b.position.x += 0.2f; // câmera seguindo o jogador
    b.view = glm::lookAt(b.position, glm::vec3(0.2f, 0.0f, 2.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    CHECK_FALSE(taa::isCameraCut(a, b));
    CameraData far = a;
    far.position.x += 30.0f; // teleporte
    far.view = glm::lookAt(far.position, glm::vec3(30.0f, 0.0f, 2.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    CHECK(taa::isCameraCut(a, far));
    CameraData turned = a; // mesma posição, olhando para outro lado
    turned.view = glm::lookAt(a.position, a.position + glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    CHECK(taa::isCameraCut(a, turned));
}

TEST_CASE("TAA: modos no arquivo e o formato antigo") {
    for (Antialiasing mode : {Antialiasing::None, Antialiasing::Fxaa, Antialiasing::Taa}) {
        CHECK(parseAntialiasing(antialiasingKey(mode)) == mode);
    }
    CHECK_FALSE(parseAntialiasing("msaa").has_value());

    Scene scene;
    scene.environment().antialiasing = Antialiasing::None;
    std::string text = SceneSerializer::toString(scene);
    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, text));
    CHECK(loaded.environment().antialiasing == Antialiasing::None);

    // Cenas antigas guardavam um booleano (FXAA ligado ou não).
    const auto legacy = [&](const char* from, const char* to) {
        std::string old = text;
        const std::string key = "\"antialiasing\": \"none\"";
        const auto at = old.find(key);
        REQUIRE(at != std::string::npos);
        old.replace(at, key.size(), std::string("\"antialiasing\": ") + from);
        Scene s;
        REQUIRE(SceneSerializer::fromString(s, old));
        CHECK(std::string(antialiasingKey(s.environment().antialiasing)) == to);
    };
    legacy("true", "fxaa");
    legacy("false", "none");
}
