#include "izi/scene/SceneTemplates.h"

#include "izi/scene/Scene.h"

#include <cmath>
#include <format>

namespace izi {

namespace {

constexpr glm::vec4 kGround{0.32f, 0.30f, 0.27f, 1.0f};
constexpr glm::vec4 kStone{0.45f, 0.43f, 0.40f, 1.0f};
constexpr glm::vec4 kPlayer{0.75f, 0.12f, 0.08f, 1.0f};

Entity addBox(Scene& scene, std::string name, glm::vec3 center, glm::vec3 size, glm::vec4 color,
              DepthLayer layer, bool collider) {
    Entity entity = scene.createEntity(std::move(name));
    auto& transform = entity.get<TransformComponent>();
    transform.position = center;
    transform.scale = size;
    entity.add<LayerComponent>(LayerComponent{layer});
    entity.add<MeshRendererComponent>(MeshRendererComponent{"cube", color});
    if (collider) {
        entity.add<BoxCollider2DComponent>();
    }
    return entity;
}

Entity addPlayerAndCamera(Scene& scene, glm::vec3 spawn) {
    Entity player = addBox(scene, "Jogador", spawn, {0.7f, 1.7f, 0.7f}, kPlayer,
                           DepthLayer::Gameplay, true);
    player.add<CharacterControllerComponent>();

    Entity camera = scene.createEntity("Câmera");
    SideCameraComponent sideCamera;
    sideCamera.target = player.id();
    camera.add<SideCameraComponent>(sideCamera);
    camera.get<TransformComponent>().position = spawn + glm::vec3(0.0f, 2.0f, 14.0f);
    return player;
}

// Pseudo-aleatório determinístico: o cenário varia, mas é o mesmo a cada execução.
float hash01(int i) {
    const float s = std::sin(static_cast<float>(i) * 12.9898f) * 43758.5453f;
    return s - std::floor(s);
}

} // namespace

void buildStarterScene(Scene& scene) {
    scene.clear();
    scene.name() = "Nova cena";
    addBox(scene, "Chão", {0.0f, -0.5f, 0.0f}, {40.0f, 1.0f, 4.0f}, kGround, DepthLayer::Gameplay,
           true);
    addBox(scene, "Plataforma", {6.0f, 2.0f, 0.0f}, {4.0f, 0.5f, 2.5f}, kStone,
           DepthLayer::Gameplay, true);
    addPlayerAndCamera(scene, {-4.0f, 1.0f, 0.0f});
}

void buildDemoScene(Scene& scene) {
    scene.clear();
    scene.name() = "Demonstração";

    // Plano de jogo
    addBox(scene, "Chão A", {-10.0f, -0.5f, 0.0f}, {30.0f, 1.0f, 4.0f}, kGround,
           DepthLayer::Gameplay, true);
    addBox(scene, "Chão B", {24.0f, -0.5f, 0.0f}, {32.0f, 1.0f, 4.0f}, kGround,
           DepthLayer::Gameplay, true);
    addBox(scene, "Caixa", {-4.0f, 0.5f, 0.0f}, {1.2f, 1.0f, 1.5f}, kStone, DepthLayer::Gameplay,
           true);
    addBox(scene, "Plataforma 1", {12.0f, 2.0f, 0.0f}, {3.0f, 0.5f, 2.5f}, kStone,
           DepthLayer::Gameplay, true);
    addBox(scene, "Plataforma 2", {17.5f, 3.6f, 0.0f}, {3.0f, 0.5f, 2.5f}, kStone,
           DepthLayer::Gameplay, true);
    addBox(scene, "Bloco", {26.0f, 1.0f, 0.0f}, {2.0f, 2.0f, 2.0f}, kStone, DepthLayer::Gameplay,
           true);
    addBox(scene, "Parede", {-25.5f, 4.0f, 0.0f}, {1.0f, 10.0f, 4.0f}, kStone,
           DepthLayer::Gameplay, true);

    // Fundo
    addBox(scene, "Terreno distante", {0.0f, -3.5f, -32.0f}, {260.0f, 1.0f, 60.0f}, kGround,
           DepthLayer::Background, false);
    for (int i = 0; i < 30; ++i) {
        const float depth = -10.0f - 9.0f * static_cast<float>(i % 4) - 6.0f * hash01(i);
        const float height = 6.0f + 18.0f * hash01(i + 100);
        const float width = 3.0f + 4.0f * hash01(i + 200);
        const float x = -60.0f + 6.5f * static_cast<float>(i) + 3.0f * hash01(i + 300);
        const float shade = 0.35f + 0.15f * hash01(i + 400);
        addBox(scene, std::format("Prédio {:02}", i + 1), {x, height * 0.5f - 3.0f, depth},
               {width, height, width}, {shade, shade * 1.02f, shade * 1.08f, 1.0f},
               DepthLayer::Background, false);
    }

    // Horizonte
    for (int i = 0; i < 8; ++i) {
        const float x = -120.0f + 35.0f * static_cast<float>(i);
        const float height = 30.0f + 40.0f * hash01(i + 500);
        addBox(scene, std::format("Montanha {}", i + 1),
               {x, height * 0.5f - 3.0f, -110.0f - 20.0f * hash01(i + 600)}, {28.0f, height, 20.0f},
               {0.4f, 0.42f, 0.46f, 1.0f}, DepthLayer::Far, false);
    }

    // Primeiro plano
    int column = 1;
    for (float x : {-9.0f, 7.0f, 23.0f, 39.0f}) {
        addBox(scene, std::format("Coluna {}", column++), {x, 4.0f, 5.0f}, {0.9f, 12.0f, 0.9f},
               {0.05f, 0.05f, 0.06f, 1.0f}, DepthLayer::Foreground, false);
    }

    addPlayerAndCamera(scene, {-14.0f, 2.0f, 0.0f});
}

} // namespace izi
