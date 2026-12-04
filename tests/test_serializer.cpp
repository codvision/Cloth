#include <doctest/doctest.h>

#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/scene/SceneTemplates.h>

#include <filesystem>

using namespace izi;

TEST_CASE("Salvar e carregar preserva a cena (ida e volta)") {
    Scene original;
    buildDemoScene(original);
    original.environment().fogDensity = 0.07f;
    original.gameplayPlane().z = 1.5f;

    const std::string text = SceneSerializer::toString(original);
    Scene loaded;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::fromString(loaded, text, &error), error);

    CHECK(loaded.entityCount() == original.entityCount());
    CHECK(loaded.name() == original.name());
    CHECK(loaded.environment().fogDensity == doctest::Approx(0.07f));
    CHECK(loaded.gameplayPlane().z == doctest::Approx(1.5f));

    // Serializar de novo deve dar exatamente o mesmo texto (arquivos estáveis no git).
    CHECK(SceneSerializer::toString(loaded) == text);

    Entity player = loaded.findByName("Jogador");
    REQUIRE(player);
    CHECK(player.has<CharacterControllerComponent>());
    CHECK(loaded.findByName("Câmera").get<SideCameraComponent>().target == player.id());
}

TEST_CASE("Arquivo inválido não altera a cena atual") {
    Scene scene;
    buildStarterScene(scene);
    const std::size_t count = scene.entityCount();

    std::string error;
    CHECK_FALSE(SceneSerializer::fromString(scene, "{ isto não é json", &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(SceneSerializer::fromString(scene, R"({"format":"outro"})", &error));
    CHECK_FALSE(SceneSerializer::fromString(scene, R"({"format":"izi-scene","version":999})", &error));
    CHECK(scene.entityCount() == count);
}

TEST_CASE("Campos desconhecidos são ignorados e ausentes usam o padrão") {
    const char* text = R"({
        "format": "izi-scene", "version": 1, "campoNovo": 42,
        "entities": [
            {"id": "00000000000000ff", "name": "Caixa",
             "components": {"meshRenderer": {"mesh": "sphere"}, "componenteFuturo": {}}}
        ]
    })";
    Scene scene;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::fromString(scene, text, &error), error);
    Entity box = scene.findById(UUID(0xff));
    REQUIRE(box);
    CHECK(box.get<MeshRendererComponent>().mesh == "sphere");
    CHECK(box.get<MeshRendererComponent>().color == glm::vec4(0.8f, 0.8f, 0.8f, 1.0f));
    CHECK(box.get<TransformComponent>().scale == glm::vec3(1.0f));
}

TEST_CASE("Salvar em arquivo e carregar de volta") {
    Scene scene;
    buildStarterScene(scene);
    const auto path = std::filesystem::temp_directory_path() / "izi_teste.izscene";

    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::save(scene, path, &error), error);
    Scene loaded;
    REQUIRE_MESSAGE(SceneSerializer::load(loaded, path, &error), error);
    CHECK(loaded.entityCount() == scene.entityCount());
    std::filesystem::remove(path);

    CHECK_FALSE(SceneSerializer::load(loaded, path, &error)); // não existe mais
}
