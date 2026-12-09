// A cena de demonstração jogada de verdade (sem tela): garante que o exemplo do
// repositório abre no formato atual e que dá para andar em todas as direções.

#include <doctest/doctest.h>

#include <izi/physics/PhysicsWorld.h>
#include <izi/scene/Components.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/scene/Systems.h>
#include <izi/script/ScriptRuntime.h>

#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>

using namespace izi;

namespace {

constexpr float kDt = 1.0f / 60.0f;
const std::filesystem::path kDemo = IZI_SAMPLES_DIR "/demo";

struct Demo {
    Scene scene;
    Entity player;

    Demo() {
        std::string error;
        REQUIRE_MESSAGE(SceneSerializer::load(scene, kDemo / "cenas/demo.izscene", &error), error);
        scene.setScriptLoader(fileScriptLoader(kDemo));
        player = scene.findByName("Jogador");
        REQUIRE(player);
        scene.beginPlay();
        step({}, 90); // cai e assenta no chão
    }

    void step(const PlayerInput& input, int frames) {
        for (int i = 0; i < frames; ++i) {
            scene.update(kDt, input);
            scene.fixedUpdate(kDt);
            scene.lateUpdate(kDt, 1.0f);
        }
    }

    glm::vec3 position() const { return player.get<TransformComponent>().position; }
    entt::entity zone() const {
        for (auto [e, state] : scene.registry().view<const CameraStateComponent>().each()) {
            return state.zone;
        }
        return entt::null;
    }
};

PlayerInput move(float x, float y) {
    PlayerInput input;
    input.moveX = x;
    input.moveY = y;
    return input;
}

} // namespace

TEST_CASE("Demo está salva no formato atual (Z para cima)") {
    const auto text = SceneSerializer::loadText(kDemo / "cenas/demo.izscene");
    REQUIRE(text);
    const auto root = nlohmann::json::parse(*text);
    CHECK(root.at("version").get<int>() == SceneSerializer::kFormatVersion);
    CHECK_FALSE(root.contains("gameplayPlane"));
}

TEST_CASE("Demo: o jogador anda para os lados, para dentro e para fora da cena") {
    Demo demo;
    const glm::vec3 start = demo.position();
    CHECK(demo.player.get<CharacterStateComponent>().grounded);

    demo.step(move(1, 0), 40); // D: para a direita (+X)
    const glm::vec3 right = demo.position();
    CHECK(right.x > start.x + 2.0f);
    CHECK(std::abs(right.y - start.y) < 0.3f);

    demo.step(move(0, 1), 40); // W: para dentro da cena (+Y)
    const glm::vec3 inside = demo.position();
    CHECK(inside.y > right.y + 2.0f);
    CHECK(std::abs(inside.x - right.x) < 0.5f);

    demo.step(move(0, -1), 60); // S: volta e passa para a frente
    CHECK(demo.position().y < inside.y - 4.0f);
    CHECK(demo.player.get<CharacterStateComponent>().grounded);
}

TEST_CASE("Demo: andar sobre a moeda coleta pelo gatilho") {
    Demo demo;
    REQUIRE(demo.scene.findByName("Moeda 1").has<TriggerComponent>());
    demo.step(move(1, 0), 40); // passa pela Moeda 1 (x = -10), ainda longe da Moeda 2 (x = -7)
    CHECK(demo.position().x < -8.6f);
    demo.step({}, 20);         // a animação de saída dura 8 passos
    CHECK_FALSE(demo.scene.findByName("Moeda 1"));
    CHECK(demo.scene.findByName("Moeda 2"));
    REQUIRE(demo.scene.scripts());
    CHECK(demo.scene.scripts()->failedCount() == 0);
}

TEST_CASE("Demo: a mureta do fundo e o limite da frente seguram o jogador") {
    Demo demo;
    demo.step(move(0, 1), 240);
    CHECK(demo.position().y < 5.0f);
    CHECK(demo.position().z > -0.1f); // não caiu
    demo.step(move(0, -1), 300);
    CHECK(demo.position().y > -4.0f);
    CHECK(demo.position().z > -0.1f);
}

TEST_CASE("Demo: chegar ao muro troca para a câmera fixa do canto") {
    Demo demo;
    CHECK(static_cast<bool>(demo.zone() == entt::null));
    demo.step(move(-1, 0), 150);
    CHECK(demo.position().z > -0.1f); // a câmera girou, mas o controle não levou o jogador para a borda
    REQUIRE(static_cast<bool>(demo.zone() != entt::null));
    const auto& zone = demo.scene.registry().get<CameraZoneComponent>(demo.zone());
    CHECK(zone.mode == CameraMode::Fixed);
}

TEST_CASE("Demo: cair no abismo renasce no início e a câmera corta na hora") {
    Demo demo;
    const glm::vec3 start = demo.position();
    const auto startCamera = demo.scene.activeCamera();
    REQUIRE(startCamera);
    // Nada visível entre o jogador e a lente no começo: a câmera fica na distância da tomada
    // (o limite da frente é invisível e não empurra a câmera).
    for (auto [e, state] : demo.scene.registry().view<const CameraStateComponent>().each()) {
        CHECK(state.wallDistance < 0.0f);
    }
    const std::uint32_t before = demo.player.get<CharacterStateComponent>().respawns;
    // Leva o jogador para cima do vão entre os chãos.
    const glm::vec3 pit{6.5f, 0.0f, 1.0f};
    demo.player.get<TransformComponent>().position = pit;
    demo.scene.physics()->teleportCharacter(demo.player.handle(), pit);
    for (int i = 0; i < 300 && demo.player.get<CharacterStateComponent>().respawns == before; ++i) {
        demo.step({}, 1);
    }
    REQUIRE(demo.player.get<CharacterStateComponent>().respawns == before + 1);
    CHECK(glm::distance(glm::vec2(demo.position()), glm::vec2(start)) < 0.5f); // renasce no ponto inicial
    const auto camera = demo.scene.activeCamera();
    REQUIRE(camera);
    CHECK(glm::distance(camera->position, startCamera->position) < 1.5f);
}

TEST_CASE("Demo: o porão abre com as luzes que fazem sombra") {
    Scene scene;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::load(scene, kDemo / "cenas/porao.izscene", &error), error);
    CHECK(scene.environment().localShadows);
    CHECK(scene.environment().volumetricFog);
    CHECK(scene.environment().sunIntensity == doctest::Approx(0.0f));
    int shadowed = 0;
    for (auto [e, light] : scene.registry().view<const SpotLightComponent>().each()) {
        shadowed += light.castShadows ? 1 : 0;
    }
    for (auto [e, light] : scene.registry().view<const PointLightComponent>().each()) {
        shadowed += light.castShadows ? 1 : 0;
    }
    CHECK(shadowed == 3);
    // As luminárias não projetam sombra (a luz fica dentro delas).
    for (const char* name : {"Lâmpada do meio", "Vela"}) {
        const Entity lamp = scene.findByName(name);
        REQUIRE(lamp);
        CHECK_FALSE(lamp.get<MeshRendererComponent>().castShadows);
    }
}

TEST_CASE("Serialização: luzes guardam se projetam sombra; névoa volumétrica") {
    Scene scene;
    Entity spot = scene.createEntity("Spot");
    spot.add<SpotLightComponent>().castShadows = false;
    Entity point = scene.createEntity("Ponto");
    point.add<PointLightComponent>();
    scene.environment().localShadows = false;
    scene.environment().volumetricFog = true;
    scene.environment().volumetricDensity = 0.11f;
    scene.environment().volumetricAnisotropy = 0.7f;
    const std::string text = SceneSerializer::toString(scene);
    Scene back;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::fromString(back, text, &error), error);
    CHECK_FALSE(back.findByName("Spot").get<SpotLightComponent>().castShadows);
    CHECK(back.findByName("Ponto").get<PointLightComponent>().castShadows);
    CHECK_FALSE(back.environment().localShadows);
    CHECK(back.environment().volumetricFog);
    CHECK(back.environment().volumetricDensity == doctest::Approx(0.11f));
    CHECK(back.environment().volumetricAnisotropy == doctest::Approx(0.7f));
}

TEST_CASE("Demo: os postes são cópias ligadas do prefab e acompanham mudanças nele") {
    Scene scene;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::load(scene, kDemo / "cenas/demo.izscene", &error), error);
    const auto text = SceneSerializer::loadText(kDemo / "prefabs/poste.izprefab");
    REQUIRE(text);
    const std::vector<Entity> postes = SceneSerializer::prefabInstances(scene, "prefabs/poste.izprefab");
    REQUIRE(postes.size() == 3);

    // A cena guardada já está em dia com o arquivo: abrir não muda nada.
    for (Entity poste : postes) {
        CHECK_FALSE(SceneSerializer::syncPrefab(scene, poste, *text));
        SceneSerializer::recordPrefabOverrides(scene, poste, *text);
        CHECK(poste.get<PrefabLinkComponent>().overrides == std::vector<std::string>{"name"});
    }
    const std::string before = SceneSerializer::toString(scene);

    // Haste mais grossa no prefab: os três postes acompanham, cada um no seu lugar e com o
    // som (e o script de piscar) que só a sua lâmpada tem.
    nlohmann::json prefab = nlohmann::json::parse(*text);
    for (auto& item : prefab["entities"]) {
        if (item["name"] == "Haste") {
            item["components"]["transform"]["scale"] = {0.3, 0.3, 3.2};
        }
    }
    for (Entity poste : postes) {
        const glm::vec3 position = poste.get<TransformComponent>().position;
        CHECK(SceneSerializer::syncPrefab(scene, poste, prefab.dump()));
        CHECK(poste.get<TransformComponent>().position == position);
        CHECK(poste.name().starts_with("Poste "));
        int lamps = 0;
        for (entt::entity child : scene.childrenOf(poste.handle())) {
            Entity entity = scene.wrap(child);
            if (entity.name() == "Haste") {
                CHECK(entity.get<TransformComponent>().scale.x == doctest::Approx(0.3f));
            } else if (entity.name() == "Lâmpada") {
                CHECK(entity.has<AudioSourceComponent>());
                ++lamps;
            }
        }
        CHECK(lamps == 1);
    }
    CHECK(scene.findByName("Poste 2"));
    CHECK(SceneSerializer::toString(scene) != before);
}
