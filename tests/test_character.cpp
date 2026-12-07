#include <doctest/doctest.h>

#include <izi/scene/Scene.h>

#include <glm/geometric.hpp>

#include <cmath>

using namespace izi;

namespace {

constexpr float kDt = 1.0f / 60.0f;

// Chão em z = 0 (Z para cima), personagem com a origem nos pés.
struct World {
    Scene scene;
    Entity player;

    World() {
        Entity ground = scene.createEntity("Chão");
        ground.get<TransformComponent>().position = {0, 0, -0.5f};
        ground.get<TransformComponent>().scale = {100, 100, 1};
        ground.add<BoxColliderComponent>();

        player = scene.createEntity("Jogador");
        player.get<TransformComponent>().position = {0, 0, 2};
        CapsuleColliderComponent capsule;
        capsule.offset = {0, 0, 0.85f};
        player.add<CapsuleColliderComponent>(capsule);
        player.add<CharacterControllerComponent>();
        scene.beginPlay();
    }

    void step(const PlayerInput& input = {}, int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            scene.update(kDt, input);
            scene.fixedUpdate(kDt);
            scene.lateUpdate(kDt, 1.0f);
        }
    }

    Entity box(const char* name, glm::vec3 center, glm::vec3 size) {
        Entity e = scene.createEntity(name);
        e.get<TransformComponent>().position = center;
        e.get<TransformComponent>().scale = size;
        e.add<BoxColliderComponent>();
        return e;
    }

    glm::vec3 position() const { return player.get<TransformComponent>().position; }
    const CharacterStateComponent& state() const { return player.get<CharacterStateComponent>(); }
};

} // namespace

TEST_CASE("Personagem cai e para em pé no chão (Z para cima)") {
    World world;
    world.step({}, 120);
    CHECK(world.state().grounded);
    CHECK(std::abs(world.position().z) < 0.05f); // pés no chão (folga do CharacterVirtual)
    CHECK(world.state().groundNormal.z == doctest::Approx(1.0f).epsilon(0.01));
}

TEST_CASE("Anda livre nos dois eixos do chão, relativo à câmera") {
    World world;
    world.step({}, 30);
    const glm::vec3 start = world.position();
    SUBCASE("direita = +X") {
        world.step({.moveX = 1.0f}, 60);
        CHECK(world.position().x > start.x + 3.0f);
        CHECK(std::abs(world.position().y - start.y) < 0.05f);
    }
    SUBCASE("frente = +Y (para dentro da cena)") {
        world.step({.moveY = 1.0f}, 60);
        CHECK(world.position().y > start.y + 3.0f);
        CHECK(std::abs(world.position().x - start.x) < 0.05f);
    }
    SUBCASE("diagonal não é mais rápida") {
        world.step({.moveX = 1.0f, .moveY = 1.0f}, 90);
        const float speed = glm::length(glm::vec2(world.state().velocity));
        CHECK(speed == doctest::Approx(world.player.get<CharacterControllerComponent>().runSpeed).epsilon(0.02));
    }
    CHECK(std::abs(world.position().z - start.z) < 0.05f);
}

TEST_CASE("Entrada segue o ângulo da câmera") {
    World world;
    Entity camera = world.scene.createEntity("Câmera");
    CameraComponent component;
    component.target = world.player.id();
    component.framing.yaw = 90.0f; // olhando para -X: a direita da tela é +Y
    component.follow.handheld = 0.0f;
    camera.add<CameraComponent>(component);
    world.scene.endPlay();
    world.scene.beginPlay();
    world.step({}, 30);
    const glm::vec3 start = world.position();
    world.step({.moveX = 1.0f}, 60);
    CHECK(world.position().y > start.y + 3.0f);
    CHECK(std::abs(world.position().x - start.x) < 0.2f);
}

TEST_CASE("Personagem vira para onde anda") {
    World world;
    world.step({}, 30);
    world.step({.moveX = 1.0f}, 60);
    CHECK(world.player.get<TransformComponent>().rotation.z == doctest::Approx(90.0f).epsilon(0.01));
    world.step({.moveY = 1.0f}, 60);
    CHECK(std::abs(std::remainder(world.player.get<TransformComponent>().rotation.z - 180.0f, 360.0f)) < 1.0f);
}

TEST_CASE("Pulo sobe em Z e volta ao chão") {
    World world;
    world.step({}, 60);
    const float groundZ = world.position().z;

    world.step({.jumpPressed = true, .jumpHeld = true});
    float peak = groundZ;
    for (int i = 0; i < 120; ++i) {
        world.step({.jumpHeld = true});
        peak = std::max(peak, world.position().z);
    }
    CHECK(peak > groundZ + 1.0f);
    CHECK(world.state().grounded);
    CHECK(world.state().jumps == 1);
    CHECK(world.state().landings >= 2); // queda inicial + pouso do pulo
}

TEST_CASE("Soltar o pulo cedo resulta em pulo mais baixo") {
    auto jumpPeak = [](bool hold) {
        World world;
        world.step({}, 60);
        world.step({.jumpPressed = true, .jumpHeld = true});
        float peak = world.position().z;
        for (int i = 0; i < 90; ++i) {
            world.step({.jumpHeld = hold && i < 60});
            peak = std::max(peak, world.position().z);
        }
        return peak;
    };
    CHECK(jumpPeak(false) < jumpPeak(true) - 0.5f);
}

TEST_CASE("Parede bloqueia o movimento") {
    World world;
    world.box("Parede", {3, 0, 2}, {1, 10, 4});
    world.step({.moveX = 1.0f}, 180);
    CHECK(world.position().x == doctest::Approx(2.5f - 0.3f).epsilon(0.02)); // rente à parede
    CHECK(std::abs(world.state().velocity.x) < 0.1f); // parou de forçar contra ela
}

TEST_CASE("Qualquer camada colide (camadas só organizam)") {
    World world;
    Entity backdrop = world.box("Fundo", {3, 0, 2}, {1, 10, 4});
    backdrop.add<LayerComponent>(LayerComponent{DepthLayer::Background});
    world.step({.moveX = 1.0f}, 120);
    CHECK(world.position().x < 2.5f);
}

TEST_CASE("Sobe degraus baixos sem pular") {
    World world;
    world.box("Degrau", {11, 0, 0.1f}, {20, 10, 0.2f});
    world.step({.moveX = 1.0f}, 120);
    CHECK(world.position().x > 3.0f);
    CHECK(world.position().z == doctest::Approx(0.2f).epsilon(0.05));
}

TEST_CASE("Plataforma cinemática carrega o personagem") {
    World world;
    world.scene.destroyEntity(world.scene.findByName("Chão"));
    Entity platform = world.box("Plataforma", {0, 0, -0.25f}, {4, 4, 0.5f});
    RigidBodyComponent body;
    body.type = BodyType::Kinematic;
    platform.add<RigidBodyComponent>(body);
    world.step({}, 60);
    REQUIRE(world.state().grounded);
    const float startX = world.position().x;
    for (int i = 0; i < 60; ++i) {
        platform.get<TransformComponent>().position.x += 2.0f * kDt; // 2 m/s
        world.step();
    }
    CHECK(world.position().x - startX == doctest::Approx(2.0f).epsilon(0.1));
    CHECK(world.state().grounded);
}

TEST_CASE("Personagem empurra caixas dinâmicas") {
    World world;
    Entity crate = world.box("Caixa", {1.5f, 0, 0.5f}, {1, 1, 1});
    RigidBodyComponent body;
    body.mass = 10.0f;
    crate.add<RigidBodyComponent>(body);
    world.step({}, 30);
    world.step({.moveX = 1.0f}, 120);
    CHECK(crate.get<TransformComponent>().position.x > 2.5f);
}

TEST_CASE("Cair do mundo volta ao ponto inicial") {
    World world;
    world.player.get<CharacterControllerComponent>().killZ = -5.0f;
    world.scene.destroyEntity(world.scene.findByName("Chão"));
    world.step({}, 120);
    CHECK(world.position().z > -5.0f);
}
