#include <doctest/doctest.h>

#include <izi/scene/Scene.h>

#include <cmath>

using namespace izi;

namespace {

constexpr float kDt = 1.0f / 60.0f;

struct World {
    Scene scene;
    Entity player;

    World() {
        Entity ground = scene.createEntity("Chão");
        ground.get<TransformComponent>().position = {0, -0.5f, 0};
        ground.get<TransformComponent>().scale = {100, 1, 4};
        ground.add<BoxCollider2DComponent>();

        player = scene.createEntity("Jogador");
        player.get<TransformComponent>().position = {0, 3, 0};
        player.get<TransformComponent>().scale = {0.7f, 1.7f, 0.7f};
        player.add<BoxCollider2DComponent>();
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

    glm::vec3 position() const { return player.get<TransformComponent>().position; }
    const CharacterStateComponent& state() const { return player.get<CharacterStateComponent>(); }
};

} // namespace

TEST_CASE("Personagem cai e para em cima do chão") {
    World world;
    world.step({}, 120);
    CHECK(world.state().grounded);
    // Metade da altura acima de y = 0. O Box2D trabalha com uma folga de contato de 5 mm.
    CHECK(std::abs(world.position().y - 0.85f) < 0.01f);
}

TEST_CASE("Personagem anda para a direita") {
    World world;
    world.step({}, 60);
    const float startX = world.position().x;
    world.step({.moveX = 1.0f}, 60);
    CHECK(world.position().x > startX + 5.0f);
}

TEST_CASE("Pulo sobe e volta ao chão") {
    World world;
    world.step({}, 60);
    const float groundY = world.position().y;

    world.step({.jumpPressed = true, .jumpHeld = true});
    float peak = groundY;
    for (int i = 0; i < 120; ++i) {
        world.step({.jumpHeld = true});
        peak = std::max(peak, world.position().y);
    }
    CHECK(peak > groundY + 2.0f);
    CHECK(world.state().grounded);
}

TEST_CASE("Soltar o pulo cedo resulta em pulo mais baixo") {
    auto jumpPeak = [](bool hold) {
        World world;
        world.step({}, 60);
        world.step({.jumpPressed = true, .jumpHeld = true});
        float peak = world.position().y;
        for (int i = 0; i < 90; ++i) {
            world.step({.jumpHeld = hold && i < 60});
            peak = std::max(peak, world.position().y);
        }
        return peak;
    };
    CHECK(jumpPeak(false) < jumpPeak(true) - 1.0f);
}

TEST_CASE("Parede bloqueia o movimento") {
    World world;
    Entity wall = world.scene.createEntity("Parede");
    wall.get<TransformComponent>().position = {3, 2, 0};
    wall.get<TransformComponent>().scale = {1, 4, 1};
    wall.add<BoxCollider2DComponent>();

    world.step({.moveX = 1.0f}, 180);
    CHECK(std::abs(world.position().x - (2.5f - 0.35f)) < 0.01f); // rente à parede (folga de 5 mm)
    CHECK(world.state().velocity.x == doctest::Approx(0.0f)); // parou de forçar contra ela
}

TEST_CASE("Objetos fora do plano de jogo não colidem") {
    World world;
    Entity backdrop = world.scene.createEntity("Fundo");
    backdrop.get<TransformComponent>().position = {3, 2, -10};
    backdrop.get<TransformComponent>().scale = {1, 4, 1};
    backdrop.add<BoxCollider2DComponent>();
    backdrop.add<LayerComponent>(LayerComponent{DepthLayer::Background});

    world.step({.moveX = 1.0f}, 120);
    CHECK(world.position().x > 5.0f);
}

TEST_CASE("Cair do mundo volta ao ponto inicial") {
    World world;
    world.player.get<CharacterControllerComponent>().killY = 1.0f;
    world.scene.destroyEntity(world.scene.findByName("Chão"));
    world.step({}, 120);
    CHECK(world.position().y > 1.0f);
}
