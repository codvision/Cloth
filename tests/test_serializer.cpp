#include <doctest/doctest.h>

#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/scene/SceneTemplates.h>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>

using namespace izi;

TEST_CASE("Salvar e carregar preserva a cena (ida e volta)") {
    Scene original;
    buildDemoScene(original);
    original.environment().fogDensity = 0.07f;
    original.environment().skyImage = "texturas/céu.hdr";
    original.environment().skyImageRotation = -35.0f;
    original.environment().skyImageIntensity = 1.5f;
    original.environment().reflectionIntensity = 0.4f;
    original.environment().grading.temperature = 20.0f;
    original.environment().grading.saturation = 0.7f;
    original.environment().grading.shadows = {0.9f, 0.95f, 1.1f};
    original.environment().grading.lut = "cores/filme.cube";
    original.environment().depthOfField.enabled = true;
    original.environment().depthOfField.focusDistance = 12.5f;
    original.environment().depthOfField.blurOf(DepthLayer::Far) = 1.5f;
    original.environment().depthOfField.blurOf(DepthLayer::Gameplay) = 0.25f;
    original.physicsSettings().gravity = {0.0f, 1.0f, -12.0f};

    const std::string text = SceneSerializer::toString(original);
    Scene loaded;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::fromString(loaded, text, &error), error);

    CHECK(loaded.entityCount() == original.entityCount());
    CHECK(loaded.name() == original.name());
    CHECK(loaded.environment().fogDensity == doctest::Approx(0.07f));
    CHECK(loaded.environment().skyImage == "texturas/céu.hdr");
    CHECK(loaded.environment().skyImageRotation == doctest::Approx(-35.0f));
    CHECK(loaded.environment().skyImageIntensity == doctest::Approx(1.5f));
    CHECK(loaded.environment().reflectionIntensity == doctest::Approx(0.4f));
    CHECK(loaded.environment().grading == original.environment().grading);
    CHECK(loaded.environment().depthOfField == original.environment().depthOfField);
    CHECK(loaded.physicsSettings().gravity.z == doctest::Approx(-12.0f));
    CHECK(loaded.physicsSettings().gravity.y == doctest::Approx(1.0f));

    // Serializar de novo deve dar exatamente o mesmo texto (arquivos estáveis no git).
    CHECK(SceneSerializer::toString(loaded) == text);

    Entity player = loaded.findByName("Jogador");
    REQUIRE(player);
    CHECK(player.has<CharacterControllerComponent>());
    CHECK(player.has<CapsuleColliderComponent>());
    CHECK(loaded.findByName("Câmera").get<CameraComponent>().target == player.id());
    CHECK(loaded.registry().view<CameraZoneComponent>().size() == 3);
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

TEST_CASE("Luz spot: ida e volta e ângulos sempre válidos") {
    Scene scene;
    Entity e = scene.createEntity("Holofote");
    SpotLightComponent spot;
    spot.intensity = 30.0f;
    spot.innerAngle = 12.0f;
    spot.outerAngle = 40.0f;
    e.add<SpotLightComponent>(spot);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    const SpotLightComponent back = loaded.findByName("Holofote").get<SpotLightComponent>();
    CHECK(back.intensity == doctest::Approx(30.0f));
    CHECK(back.innerAngle == doctest::Approx(12.0f));
    CHECK(back.outerAngle == doctest::Approx(40.0f));

    // Arquivo editado à mão com ângulos impossíveis: o interno fica dentro do externo.
    std::string text = SceneSerializer::toString(scene);
    const auto replace = [&](const std::string& from, const std::string& to) {
        text.replace(text.find(from), from.size(), to);
    };
    replace("\"innerAngle\": 12.0", "\"innerAngle\": 70.0");
    replace("\"outerAngle\": 40.0", "\"outerAngle\": 120.0");
    Scene fixed;
    REQUIRE(SceneSerializer::fromString(fixed, text));
    const SpotLightComponent clamped = fixed.findByName("Holofote").get<SpotLightComponent>();
    CHECK(clamped.outerAngle == doctest::Approx(89.0f));
    CHECK(clamped.innerAngle == doctest::Approx(70.0f));
    float inner = 50.0f;
    float outer = 20.0f;
    clampSpotAngles(inner, outer);
    CHECK(inner < outer);
}

namespace {

// Acha o primeiro objeto JSON que tem `key` (em qualquer profundidade).
nlohmann::json* findWithKey(nlohmann::json& node, const char* key) {
    if (node.is_object()) {
        if (node.contains(key)) {
            return &node;
        }
        for (auto& [name, child] : node.items()) {
            if (auto* found = findWithKey(child, key)) {
                return found;
            }
        }
    } else if (node.is_array()) {
        for (auto& child : node) {
            if (auto* found = findWithKey(child, key)) {
                return found;
            }
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("Zona de câmera: pontos do trilho e 'só por script' (e arquivos antigos com início e fim)") {
    Scene original;
    Entity zone = original.createEntity("Zona");
    CameraZoneComponent component;
    component.mode = CameraMode::Rail;
    component.railPoints = {{-5, -8, 2}, {0, -7, 3}, {5, -8, 2}};
    component.scriptOnly = true;
    zone.add<CameraZoneComponent>(component);

    const std::string text = SceneSerializer::toString(original);
    Scene loaded;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::fromString(loaded, text, &error), error);
    Entity loadedZone = loaded.findByName("Zona");
    REQUIRE(loadedZone);
    const auto& back = loadedZone.get<CameraZoneComponent>();
    REQUIRE(back.railPoints.size() == 3);
    CHECK(back.railPoints[1] == glm::vec3(0, -7, 3));
    CHECK(back.scriptOnly);

    auto root = nlohmann::json::parse(text);
    nlohmann::json* data = findWithKey(root, "railPoints");
    REQUIRE(data);
    data->erase("railPoints");
    data->erase("scriptOnly");
    (*data)["railStart"] = {-3, -9, 1};
    (*data)["railEnd"] = {4, -9, 1};
    Scene legacy;
    REQUIRE_MESSAGE(SceneSerializer::fromString(legacy, root.dump(), &error), error);
    Entity legacyZone = legacy.findByName("Zona");
    REQUIRE(legacyZone);
    const auto& old = legacyZone.get<CameraZoneComponent>();
    REQUIRE(old.railPoints.size() == 2);
    CHECK(old.railPoints.front() == glm::vec3(-3, -9, 1));
    CHECK(old.railPoints.back() == glm::vec3(4, -9, 1));
    CHECK_FALSE(old.scriptOnly);
}

TEST_CASE("arquivo com tipos errados não derruba a leitura") {
    Scene scene;
    std::string error;
    // Cabeçalho com tipos trocados: recusa com mensagem, sem exceção.
    CHECK_FALSE(SceneSerializer::fromString(scene, R"({"format":["x"],"version":2})", &error));
    CHECK_FALSE(SceneSerializer::fromString(scene, R"({"format":"izi-scene","version":"2"})", &error));
    CHECK_FALSE(SceneSerializer::fromString(scene, R"({"format":"izi-scene","version":1e300})", &error));
    CHECK(SceneSerializer::instantiate(scene, R"({"format":"izi-prefab","version":[],"entities":[]})").empty());

    // Valores absurdos dentro dos componentes ficam com o padrão.
    const char* text = R"({"format":"izi-scene","version":2,"entities":[{"id":"00000000000000a1","name":"A",
        "components":{"transform":{"position":[1,"x",3],"scale":[1e300,1,1]},
                      "pointLight":{"intensity":1e300,"range":"longe"}}}]})";
    REQUIRE(SceneSerializer::fromString(scene, text, &error));
    Entity a = scene.findByName("A");
    REQUIRE(a);
    CHECK(a.get<TransformComponent>().position == glm::vec3(0.0f));
    CHECK(a.get<TransformComponent>().scale == glm::vec3(1.0f));
    CHECK(std::isfinite(a.get<PointLightComponent>().intensity));

    // Cena versão 1 (convertida) com campos de tipo errado.
    const char* v1 = R"({"format":"izi-scene","version":1,"entities":[{"id":"00000000000000b2","name":"B",
        "components":{"boxCollider2D":{"size":[1,1],"friction":"muito"},"rigidBody2D":{"fixedRotation":3},
                      "animator":{"followCharacter":"sim"},"transform":{}}}]})";
    CHECK(SceneSerializer::fromString(scene, v1, &error));
}

TEST_CASE("nome com UTF-8 quebrado ainda é salvo") {
    Scene scene;
    scene.createEntity(std::string("Caixa \xff\xfe"));
    const std::string text = SceneSerializer::toString(scene); // não pode lançar exceção
    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, text));
    CHECK(loaded.entityCount() == 1);
}
