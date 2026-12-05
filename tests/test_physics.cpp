#include <doctest/doctest.h>

#include <izi/physics/PhysicsWorld.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>

#include <cmath>

using namespace izi;

namespace {

constexpr float kDt = 1.0f / 60.0f;

Entity addStatic(Scene& scene, const char* name, glm::vec2 center, glm::vec2 size, float angle = 0.0f) {
    Entity e = scene.createEntity(name);
    auto& t = e.get<TransformComponent>();
    t.position = {center, 0.0f};
    t.scale = {size, 1.0f};
    t.rotation.z = angle;
    e.add<BoxCollider2DComponent>();
    return e;
}

Entity addCrate(Scene& scene, glm::vec2 center, float mass = 20.0f) {
    Entity e = scene.createEntity("Caixa");
    e.get<TransformComponent>().position = {center, 0.0f};
    e.add<BoxCollider2DComponent>();
    RigidBody2DComponent body;
    body.mass = mass;
    e.add<RigidBody2DComponent>(body);
    return e;
}

Entity addPlayer(Scene& scene, glm::vec2 position) {
    Entity e = scene.createEntity("Jogador");
    auto& t = e.get<TransformComponent>();
    t.position = {position, 0.0f};
    t.scale = {0.7f, 1.7f, 0.7f};
    e.add<BoxCollider2DComponent>();
    e.add<CharacterControllerComponent>();
    return e;
}

void run(Scene& scene, int frames, const PlayerInput& input = {}) {
    for (int i = 0; i < frames; ++i) {
        scene.update(kDt, input);
        scene.fixedUpdate(kDt);
        scene.lateUpdate(kDt, 1.0f);
    }
}

} // namespace

TEST_CASE("caixa dinâmica cai e para no chão") {
    Scene scene;
    addStatic(scene, "Chão", {0, -0.5f}, {40, 1});
    Entity crate = addCrate(scene, {0, 5});
    scene.beginPlay();
    REQUIRE(scene.physics());
    CHECK(scene.physics()->bodyCount() == 2);
    run(scene, 180);
    const auto& t = crate.get<TransformComponent>();
    CHECK(std::abs(t.position.y - 0.5f) < 0.02f);
    CHECK(std::abs(t.position.x) < 0.01f);
    CHECK(crate.has<InterpolationComponent>()); // desenho suave entre passos fixos
    scene.endPlay();
    CHECK(scene.physics() == nullptr);
}

TEST_CASE("personagem sobe rampa suave e parede íngreme o bloqueia") {
    Scene scene;
    addStatic(scene, "Chão", {0, -0.5f}, {60, 1});
    // Rampa de 20°: caixa girada, metade enterrada no chão.
    addStatic(scene, "Rampa", {6, 0}, {8, 1}, 20.0f);
    Entity player = addPlayer(scene, {0, 1});
    scene.beginPlay();
    run(scene, 60);
    const float startY = player.get<TransformComponent>().position.y;
    run(scene, 90, {.moveX = 1.0f});
    const auto& state = player.get<CharacterStateComponent>();
    CHECK(player.get<TransformComponent>().position.y > startY + 1.0f);
    CHECK(state.groundNormal.y < 0.99f); // está sobre a rampa
    CHECK(state.groundNormal.y > 0.9f);

    Scene steep;
    addStatic(steep, "Chão", {0, -0.5f}, {60, 1});
    addStatic(steep, "Paredão", {4, 0}, {8, 1}, 70.0f);
    Entity climber = addPlayer(steep, {0, 1});
    steep.beginPlay();
    run(steep, 240, {.moveX = 1.0f});
    CHECK(climber.get<TransformComponent>().position.y < 1.5f); // não sobe 70°
}

TEST_CASE("descendo a rampa o personagem continua no chão") {
    Scene scene;
    addStatic(scene, "Chão", {0, -0.5f}, {60, 1});
    addStatic(scene, "Rampa", {0, 0}, {10, 1}, -15.0f); // desce para a direita
    Entity player = addPlayer(scene, {-3, 3});
    scene.beginPlay();
    run(scene, 60);
    int airborne = 0;
    for (int i = 0; i < 40; ++i) {
        run(scene, 1, {.moveX = 1.0f});
        airborne += player.get<CharacterStateComponent>().grounded ? 0 : 1;
    }
    CHECK(airborne == 0);
}

TEST_CASE("personagem empurra uma caixa e sobe em outra") {
    Scene scene;
    addStatic(scene, "Chão", {0, -0.5f}, {80, 1});
    Entity crate = addCrate(scene, {3, 0.5f});
    Entity player = addPlayer(scene, {0, 0.9f});
    scene.beginPlay();
    run(scene, 30);
    const float crateStart = crate.get<TransformComponent>().position.x;
    run(scene, 120, {.moveX = 1.0f});
    const float crateEnd = crate.get<TransformComponent>().position.x;
    CHECK(crateEnd > crateStart + 2.0f);
    CHECK(player.get<TransformComponent>().position.x < crateEnd); // empurra, não atravessa

    // Cai em cima de uma caixa pesada: fica sobre ela.
    Scene stack;
    addStatic(stack, "Chão", {0, -0.5f}, {40, 1});
    addCrate(stack, {0, 0.5f}, 200.0f);
    Entity jumper = addPlayer(stack, {0, 4});
    stack.beginPlay();
    run(stack, 120);
    CHECK(jumper.get<CharacterStateComponent>().grounded);
    CHECK(jumper.get<TransformComponent>().position.y > 1.8f); // 1 m de caixa + 0,85
}

TEST_CASE("caixa que cai no personagem para em cima dele") {
    Scene scene;
    addStatic(scene, "Chão", {0, -0.5f}, {40, 1});
    Entity player = addPlayer(scene, {0, 0.9f});
    Entity crate = addCrate(scene, {0, 4}, 5.0f);
    crate.get<RigidBody2DComponent>().fixedRotation = true;
    scene.beginPlay();
    run(scene, 90);
    const float top = player.get<TransformComponent>().position.y + 0.85f;
    CHECK(crate.get<TransformComponent>().position.y > top + 0.3f);
}

TEST_CASE("bola rola rampa abaixo") {
    Scene scene;
    addStatic(scene, "Chão", {0, -0.5f}, {60, 1});
    addStatic(scene, "Rampa", {0, 1}, {10, 0.5f}, -20.0f);
    Entity ball = scene.createEntity("Bola");
    ball.get<TransformComponent>().position = {-3, 4, 0};
    ball.add<CircleCollider2DComponent>();
    ball.add<RigidBody2DComponent>();
    scene.beginPlay();
    run(scene, 120);
    const auto& t = ball.get<TransformComponent>();
    CHECK(t.position.x > 0.0f);
    CHECK(std::abs(t.rotation.z) > 90.0f); // girou rolando
}

TEST_CASE("mudanças durante o jogo chegam à física") {
    Scene scene;
    Entity ground = addStatic(scene, "Chão", {0, -0.5f}, {40, 1});
    Entity crate = addCrate(scene, {0, 3});
    scene.beginPlay();
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 2);

    addStatic(scene, "Novo", {10, 0}, {1, 1});
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 3);

    scene.destroyEntity(ground);
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 2);

    // Mover a caixa no inspetor durante o jogo: teletransporte.
    crate.get<TransformComponent>().position = {5, 10, 0};
    run(scene, 1);
    CHECK(crate.get<TransformComponent>().position.x == doctest::Approx(5.0f));
    CHECK(crate.get<TransformComponent>().position.y > 9.0f);

    // Fora da camada de jogo não colide.
    Entity backdrop = addStatic(scene, "Fundo", {0, 0}, {5, 5});
    backdrop.add<LayerComponent>(LayerComponent{DepthLayer::Background});
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 2);
}

TEST_CASE("raio acha o colisor e a entidade") {
    Scene scene;
    Entity ground = addStatic(scene, "Chão", {0, -0.5f}, {40, 1});
    scene.beginPlay();
    run(scene, 1);
    const auto hit = scene.physics()->raycast({0, 5}, {0, -5});
    REQUIRE(hit);
    CHECK(hit->entity == ground.handle());
    CHECK(hit->point.y == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(hit->normal.y == doctest::Approx(1.0f));
    CHECK_FALSE(scene.physics()->raycast({0, 5}, {0, 1}));
}

TEST_CASE("corpos físicos e gravidade são salvos na cena") {
    Scene scene;
    scene.physicsSettings().gravity = {0.0f, -9.8f};
    Entity ball = scene.createEntity("Bola");
    CircleCollider2DComponent circle;
    circle.radius = 0.75f;
    circle.restitution = 0.6f;
    ball.add<CircleCollider2DComponent>(circle);
    RigidBody2DComponent body;
    body.type = BodyType::Kinematic;
    body.mass = 3.0f;
    body.fixedRotation = true;
    ball.add<RigidBody2DComponent>(body);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    CHECK(loaded.physicsSettings().gravity.y == doctest::Approx(-9.8f));
    Entity read = loaded.findByName("Bola");
    REQUIRE(read);
    CHECK(read.get<CircleCollider2DComponent>().radius == doctest::Approx(0.75f));
    CHECK(read.get<CircleCollider2DComponent>().restitution == doctest::Approx(0.6f));
    CHECK(read.get<RigidBody2DComponent>().type == BodyType::Kinematic);
    CHECK(read.get<RigidBody2DComponent>().fixedRotation);
    CHECK(read.get<RigidBody2DComponent>().mass == doctest::Approx(3.0f));
}

TEST_CASE("plataforma cinemática carrega o personagem") {
    Scene scene;
    Entity platform = addStatic(scene, "Plataforma", {0, 1.75f}, {4, 0.5f});
    RigidBody2DComponent body;
    body.type = BodyType::Kinematic;
    platform.add<RigidBody2DComponent>(body);
    Entity player = addPlayer(scene, {0, 2.0f + 0.85f});
    scene.beginPlay();
    run(scene, 30); // assenta na plataforma
    REQUIRE(player.get<CharacterStateComponent>().grounded);
    const float startPlayer = player.get<TransformComponent>().position.x;

    // Como um script faria: anda 2 m/s para a direita e 1 m/s para cima, por 1 s.
    for (int i = 0; i < 60; ++i) {
        auto& p = platform.get<TransformComponent>().position;
        p.x += 2.0f * kDt;
        p.y += 1.0f * kDt;
        run(scene, 1);
    }
    const glm::vec3 playerPos = player.get<TransformComponent>().position;
    CHECK(playerPos.x - startPlayer == doctest::Approx(2.0f).epsilon(0.05));
    CHECK(player.get<CharacterStateComponent>().grounded);
    // Continua apoiado em cima (topo da plataforma + meia altura do personagem).
    const float top = platform.get<TransformComponent>().position.y + 0.25f;
    CHECK(std::abs(playerPos.y - (top + 0.85f)) < 0.05f);
}
