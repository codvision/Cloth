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
    MeshRendererComponent renderer;
    renderer.color = color;
    renderer.roughness = layer == DepthLayer::Gameplay ? 0.8f : 0.9f;
    entity.add<MeshRendererComponent>(renderer);
    if (collider) {
        entity.add<BoxColliderComponent>();
    }
    return entity;
}

// Personagem: a raiz (nos pés) tem a cápsula e o controle; o corpo é um filho, com uma
// viseira escura na frente para mostrar para onde olha.
Entity addPlayerAndCamera(Scene& scene, glm::vec3 spawn) {
    Entity player = scene.createEntity("Jogador");
    player.get<TransformComponent>().position = spawn;
    player.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
    CapsuleColliderComponent capsule;
    capsule.offset = {0.0f, 0.0f, 0.85f};
    player.add<CapsuleColliderComponent>(capsule);
    player.add<CharacterControllerComponent>();

    Entity body = addBox(scene, "Corpo", spawn + glm::vec3(0.0f, 0.0f, 0.85f), {0.6f, 0.45f, 1.7f}, kPlayer,
                         DepthLayer::Gameplay, false);
    scene.setParent(body, player);
    Entity visor = addBox(scene, "Viseira", spawn + glm::vec3(0.0f, -0.23f, 1.42f), {0.42f, 0.06f, 0.16f},
                          {0.04f, 0.04f, 0.05f, 1.0f}, DepthLayer::Gameplay, false);
    visor.get<MeshRendererComponent>().roughness = 0.25f;
    scene.setParent(visor, player);

    Entity camera = scene.createEntity("Câmera");
    CameraComponent component;
    component.target = player.id();
    camera.add<CameraComponent>(component);
    return player;
}

Entity addCameraZone(Scene& scene, std::string name, glm::vec3 center, glm::vec3 size, CameraZoneComponent zone) {
    Entity entity = scene.createEntity(std::move(name));
    entity.get<TransformComponent>().position = center;
    zone.size = size;
    entity.add<CameraZoneComponent>(zone);
    return entity;
}

// Pseudo-aleatório determinístico: o cenário varia, mas é o mesmo a cada execução.
float hash01(int i) {
    const float s = std::sin(static_cast<float>(i) * 12.9898f) * 43758.5453f;
    return s - std::floor(s);
}

} // namespace

// Convenção: Z para cima, X lateral (direita da tela), Y profundidade (para dentro da
// cena). A câmera começa em -Y olhando para +Y.
void buildStarterScene(Scene& scene) {
    scene.clear();
    scene.name() = "Nova cena";
    addBox(scene, "Chão", {0.0f, 0.0f, -0.5f}, {40.0f, 12.0f, 1.0f}, kGround, DepthLayer::Gameplay, true);
    addBox(scene, "Plataforma", {6.0f, 0.0f, 2.0f}, {4.0f, 2.5f, 0.5f}, kStone, DepthLayer::Gameplay, true);
    addPlayerAndCamera(scene, {-4.0f, 0.0f, 0.0f});
}

void buildDemoScene(Scene& scene) {
    scene.clear();
    scene.name() = "Demonstração";

    // Área de jogo: chão com profundidade (anda-se para dentro e para fora da cena).
    addBox(scene, "Chão A", {-10.0f, 0.0f, -0.5f}, {30.0f, 10.0f, 1.0f}, kGround, DepthLayer::Gameplay, true);
    addBox(scene, "Chão B", {24.0f, 0.0f, -0.5f}, {32.0f, 10.0f, 1.0f}, kGround, DepthLayer::Gameplay, true);
    addBox(scene, "Caixa", {-4.0f, 1.5f, 0.5f}, {1.2f, 1.5f, 1.0f}, kStone, DepthLayer::Gameplay, true);
    Entity crate = addBox(scene, "Caixote", {-8.0f, -1.0f, 0.5f}, {1.0f, 1.0f, 1.0f},
                          {0.42f, 0.3f, 0.2f, 1.0f}, DepthLayer::Gameplay, true);
    crate.add<RigidBodyComponent>(); // empurrável
    addBox(scene, "Plataforma 1", {12.0f, 0.0f, 2.0f}, {3.0f, 2.5f, 0.5f}, kStone, DepthLayer::Gameplay, true);
    addBox(scene, "Plataforma 2", {17.5f, 1.0f, 3.6f}, {3.0f, 2.5f, 0.5f}, kStone, DepthLayer::Gameplay, true);
    addBox(scene, "Bloco", {26.0f, -1.5f, 1.0f}, {2.0f, 2.0f, 2.0f}, kStone, DepthLayer::Gameplay, true);
    addBox(scene, "Parede", {-25.5f, 0.0f, 4.0f}, {1.0f, 10.0f, 10.0f}, kStone, DepthLayer::Gameplay, true);
    addBox(scene, "Muro do fundo", {-6.0f, 5.5f, 1.0f}, {38.0f, 1.0f, 3.0f}, kStone, DepthLayer::Gameplay, true);

    // Fundo
    addBox(scene, "Terreno distante", {0.0f, 32.0f, -3.5f}, {260.0f, 60.0f, 1.0f}, kGround, DepthLayer::Background,
           false);
    for (int i = 0; i < 30; ++i) {
        const float depth = 12.0f + 10.0f * static_cast<float>(i % 4) + 6.0f * hash01(i);
        const float height = 5.0f + 13.0f * hash01(i + 100);
        const float width = 3.0f + 4.0f * hash01(i + 200);
        const float x = -60.0f + 6.5f * static_cast<float>(i) + 3.0f * hash01(i + 300);
        const float shade = 0.2f + 0.16f * hash01(i + 400);
        const float warm = hash01(i + 700) * 0.06f;
        addBox(scene, std::format("Prédio {:02}", i + 1), {x, depth, height * 0.5f - 3.0f}, {width, width, height},
               {shade + warm, shade + warm * 0.5f, shade * 1.06f, 1.0f}, DepthLayer::Background, false);
    }

    // Horizonte
    for (int i = 0; i < 8; ++i) {
        const float x = -120.0f + 35.0f * static_cast<float>(i);
        const float height = 30.0f + 40.0f * hash01(i + 500);
        addBox(scene, std::format("Montanha {}", i + 1), {x, 110.0f + 20.0f * hash01(i + 600), height * 0.5f - 3.0f},
               {28.0f, 20.0f, height}, {0.4f, 0.42f, 0.46f, 1.0f}, DepthLayer::Far, false);
    }

    // Detalhes: mostram os materiais (metal, brilho). Também colidem.
    Entity sphere = addBox(scene, "Esfera metálica", {2.0f, 2.5f, 0.75f}, {1.5f, 1.5f, 1.5f},
                           {1.0f, 0.76f, 0.33f, 1.0f}, DepthLayer::Gameplay, false);
    auto& sphereMaterial = sphere.get<MeshRendererComponent>();
    sphereMaterial.mesh = "sphere";
    sphereMaterial.metallic = 1.0f;
    sphereMaterial.roughness = 0.25f;
    sphere.add<SphereColliderComponent>();

    // Postes: um grupo vazio com a haste e a lâmpada como filhas (mover o poste move tudo).
    int lamp = 1;
    for (float x : {-18.0f, 6.0f, 21.0f}) {
        Entity group = scene.createEntity(std::format("Poste {}", lamp++));
        group.get<TransformComponent>().position = {x, 3.5f, 0.0f};
        group.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});

        Entity pole = addBox(scene, "Haste", {x, 3.5f, 1.6f}, {0.15f, 0.15f, 3.2f}, {0.08f, 0.08f, 0.09f, 1.0f},
                             DepthLayer::Gameplay, true);
        auto& poleMaterial = pole.get<MeshRendererComponent>();
        poleMaterial.mesh = "cylinder";
        poleMaterial.metallic = 0.8f;
        poleMaterial.roughness = 0.4f;
        scene.setParent(pole, group);

        Entity light = addBox(scene, "Lâmpada", {x, 3.5f, 3.35f}, {0.45f, 0.45f, 0.45f}, {1.0f, 0.85f, 0.6f, 1.0f},
                              DepthLayer::Gameplay, false);
        auto& lightMaterial = light.get<MeshRendererComponent>();
        lightMaterial.mesh = "sphere";
        lightMaterial.emissive = {1.0f, 0.72f, 0.4f};
        lightMaterial.emissiveIntensity = 8.0f;
        lightMaterial.castShadows = false;
        light.add<PointLightComponent>();
        scene.setParent(light, group);
    }

    // Primeiro plano: entre a câmera e a ação, fora do chão.
    int column = 1;
    for (float x : {-9.0f, 7.0f, 23.0f, 39.0f}) {
        Entity c = addBox(scene, std::format("Coluna {}", column++), {x, -7.0f, 4.0f}, {0.9f, 0.9f, 12.0f},
                          {0.05f, 0.05f, 0.06f, 1.0f}, DepthLayer::Foreground, false);
        c.get<MeshRendererComponent>().mesh = "cylinder";
    }

    // Tomadas: cada zona troca o enquadramento quando o jogador entra.
    CameraZoneComponent jumps;
    jumps.framing.distance = 11.0f;
    jumps.framing.pitch = 16.0f;
    jumps.framing.fov = 38.0f;
    jumps.framing.offset = {0.0f, 0.6f};
    addCameraZone(scene, "Tomada: plataformas", {15.0f, 0.0f, 3.0f}, {16.0f, 12.0f, 10.0f}, jumps);

    CameraZoneComponent corner; // câmera parada no canto, como uma câmera de vigilância
    corner.mode = CameraMode::Fixed;
    corner.fixedPosition = {7.0f, -8.0f, 4.5f};
    corner.framing.fov = 44.0f;
    corner.blendTime = 1.6f;
    addCameraZone(scene, "Tomada: canto", {-21.0f, 0.0f, 3.0f}, {8.0f, 12.0f, 8.0f}, corner);

    CameraZoneComponent dolly; // trilho: acompanha de lado e de frente ao mesmo tempo
    dolly.mode = CameraMode::Rail;
    dolly.railPoints = {{-6.0f, -10.0f, 2.4f}, {0.0f, -9.5f, 2.8f}, {6.0f, -6.0f, 1.8f}};
    dolly.framing.fov = 36.0f;
    addCameraZone(scene, "Tomada: trilho", {33.0f, 0.0f, 3.0f}, {12.0f, 12.0f, 8.0f}, dolly);

    addPlayerAndCamera(scene, {-14.0f, 0.0f, 0.0f});
}

} // namespace izi
