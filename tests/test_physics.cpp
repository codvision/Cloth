#include <doctest/doctest.h>

#include <izi/physics/PhysicsWorld.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>

#include <glm/geometric.hpp>

#include <cmath>
#include <limits>

using namespace izi;

// Z para cima. Rampas giram em Y: rotation.y negativo sobe para +X.

namespace {

constexpr float kDt = 1.0f / 60.0f;

Entity addStatic(Scene& scene, const char* name, glm::vec3 center, glm::vec3 size, float tiltY = 0.0f) {
    Entity e = scene.createEntity(name);
    auto& t = e.get<TransformComponent>();
    t.position = center;
    t.scale = size;
    t.rotation.y = tiltY;
    e.add<BoxColliderComponent>();
    return e;
}

Entity addGround(Scene& scene, float size = 60.0f) {
    return addStatic(scene, "Chão", {0, 0, -0.5f}, {size, size, 1});
}

Entity addCrate(Scene& scene, glm::vec3 center, float mass = 20.0f) {
    Entity e = scene.createEntity("Caixa");
    e.get<TransformComponent>().position = center;
    e.add<BoxColliderComponent>();
    RigidBodyComponent body;
    body.mass = mass;
    e.add<RigidBodyComponent>(body);
    return e;
}

Entity addPlayer(Scene& scene, glm::vec3 feet) {
    Entity e = scene.createEntity("Jogador");
    e.get<TransformComponent>().position = feet;
    CapsuleColliderComponent capsule;
    capsule.offset = {0, 0, 0.85f};
    e.add<CapsuleColliderComponent>(capsule);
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

TEST_CASE("caixa dinâmica cai em Z e para no chão") {
    Scene scene;
    addGround(scene);
    Entity crate = addCrate(scene, {0, 2, 5});
    scene.beginPlay();
    REQUIRE(scene.physics());
    CHECK(scene.physics()->bodyCount() == 2);
    run(scene, 180);
    const auto& t = crate.get<TransformComponent>();
    CHECK(std::abs(t.position.z - 0.5f) < 0.02f);
    CHECK(std::abs(t.position.x) < 0.01f);
    CHECK(std::abs(t.position.y - 2.0f) < 0.01f);
    CHECK(crate.has<InterpolationComponent>()); // desenho suave entre passos fixos
    scene.endPlay();
    CHECK(scene.physics() == nullptr);
}

TEST_CASE("objeto tomba e gira em 3D; travar a profundidade o mantém no plano XZ") {
    auto tumble = [](bool lockDepth) {
        Scene scene;
        addGround(scene);
        // Cai sobre a quina de um degrau: tomba.
        addStatic(scene, "Degrau", {0.6f, 0.6f, 0.25f}, {1, 1, 0.5f});
        Entity crate = addCrate(scene, {0, 0, 2.0f});
        crate.get<RigidBodyComponent>().lockDepth = lockDepth;
        scene.beginPlay();
        run(scene, 240);
        return crate.get<TransformComponent>();
    };
    const TransformComponent free = tumble(false);
    CHECK(glm::length(free.rotation) > 10.0f);
    const TransformComponent locked = tumble(true);
    CHECK(locked.position.y == doctest::Approx(0.0f));
    CHECK(std::abs(locked.rotation.x) < 0.01f); // só gira em Y (ângulos contínuos, sem 180/-180)
    CHECK(std::abs(locked.rotation.z) < 0.01f);
    CHECK(std::abs(locked.rotation.y) > 5.0f);
}

TEST_CASE("personagem sobe rampa suave e parede íngreme o bloqueia") {
    Scene scene;
    addGround(scene);
    addStatic(scene, "Rampa", {6, 0, 0}, {8, 4, 1}, -20.0f); // 20°, metade enterrada
    Entity player = addPlayer(scene, {0, 0, 0.5f});
    scene.beginPlay();
    run(scene, 60);
    const float startZ = player.get<TransformComponent>().position.z;
    run(scene, 90, {.moveX = 1.0f});
    const auto& state = player.get<CharacterStateComponent>();
    CHECK(player.get<TransformComponent>().position.z > startZ + 0.6f);
    CHECK(state.groundNormal.z < 0.99f); // está sobre a rampa
    CHECK(state.groundNormal.z > 0.9f);

    Scene steep;
    addGround(steep);
    addStatic(steep, "Paredão", {4, 0, 0}, {8, 4, 1}, -70.0f);
    Entity climber = addPlayer(steep, {0, 0, 0.5f});
    steep.beginPlay();
    run(steep, 240, {.moveX = 1.0f});
    CHECK(climber.get<TransformComponent>().position.z < 0.6f); // não sobe 70°
}

TEST_CASE("descendo a rampa o personagem continua no chão") {
    Scene scene;
    addGround(scene);
    addStatic(scene, "Rampa", {0, 0, 0}, {10, 4, 1}, 15.0f); // desce para a direita
    Entity player = addPlayer(scene, {-3, 0, 3});
    scene.beginPlay();
    run(scene, 60);
    REQUIRE(player.get<CharacterStateComponent>().grounded);
    int airborne = 0;
    for (int i = 0; i < 40; ++i) {
        run(scene, 1, {.moveX = 1.0f});
        airborne += player.get<CharacterStateComponent>().grounded ? 0 : 1;
    }
    CHECK(airborne == 0);
}

TEST_CASE("personagem empurra uma caixa e fica em cima de outra") {
    Scene scene;
    addGround(scene, 80);
    Entity crate = addCrate(scene, {3, 0, 0.5f});
    Entity player = addPlayer(scene, {0, 0, 0});
    scene.beginPlay();
    run(scene, 30);
    const float crateStart = crate.get<TransformComponent>().position.x;
    run(scene, 120, {.moveX = 1.0f});
    const float crateEnd = crate.get<TransformComponent>().position.x;
    CHECK(crateEnd > crateStart + 2.0f);
    CHECK(player.get<TransformComponent>().position.x < crateEnd); // empurra, não atravessa

    // Cai em cima de uma caixa pesada: fica sobre ela.
    Scene stack;
    addGround(stack);
    addCrate(stack, {0, 0, 0.5f}, 200.0f);
    Entity jumper = addPlayer(stack, {0, 0, 3});
    stack.beginPlay();
    run(stack, 120);
    CHECK(jumper.get<CharacterStateComponent>().grounded);
    CHECK(jumper.get<TransformComponent>().position.z == doctest::Approx(1.0f).epsilon(0.05));
}

TEST_CASE("caixa que cai no personagem para em cima dele") {
    Scene scene;
    addGround(scene);
    Entity player = addPlayer(scene, {0, 0, 0});
    Entity crate = addCrate(scene, {0, 0, 4}, 5.0f);
    crate.get<RigidBodyComponent>().lockRotation = true;
    scene.beginPlay();
    run(scene, 90);
    const float head = player.get<TransformComponent>().position.z + 1.7f;
    CHECK(crate.get<TransformComponent>().position.z > head + 0.3f);
}

TEST_CASE("bola rola rampa abaixo") {
    Scene scene;
    addGround(scene);
    addStatic(scene, "Rampa", {0, 0, 1}, {10, 4, 0.5f}, 20.0f);
    Entity ball = scene.createEntity("Bola");
    ball.get<TransformComponent>().position = {-3, 0, 4};
    ball.add<SphereColliderComponent>();
    ball.add<RigidBodyComponent>();
    scene.beginPlay();
    run(scene, 120);
    const auto& t = ball.get<TransformComponent>();
    CHECK(t.position.x > 0.0f);
    CHECK(std::abs(t.position.y) < 0.05f);
    // Girou rolando (em torno de Y).
    const glm::quat q = glm::quat(glm::radians(t.rotation));
    CHECK(std::abs(glm::angle(q)) > glm::radians(60.0f));
}

TEST_CASE("mudanças durante o jogo chegam à física") {
    Scene scene;
    Entity ground = addGround(scene);
    Entity crate = addCrate(scene, {0, 0, 3});
    scene.beginPlay();
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 2);

    addStatic(scene, "Novo", {10, 0, 0}, {1, 1, 1});
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 3);

    scene.destroyEntity(ground);
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 2);

    // Mover a caixa no inspetor durante o jogo: teletransporte.
    crate.get<TransformComponent>().position = {5, 2, 10};
    run(scene, 1);
    CHECK(crate.get<TransformComponent>().position.x == doctest::Approx(5.0f));
    CHECK(crate.get<TransformComponent>().position.y == doctest::Approx(2.0f));
    CHECK(crate.get<TransformComponent>().position.z > 9.0f);

    // Tirar o colisor tira o corpo.
    crate.remove<BoxColliderComponent>();
    run(scene, 1);
    CHECK(scene.physics()->bodyCount() == 1);
}

TEST_CASE("raio 3D acha o colisor e a entidade; ignora personagens") {
    Scene scene;
    Entity ground = addGround(scene);
    addPlayer(scene, {0, 0, 0});
    scene.beginPlay();
    run(scene, 1);
    const auto hit = scene.physics()->raycast({0, 0, 5}, {0, 0, -5});
    REQUIRE(hit);
    CHECK(static_cast<bool>(hit->entity == ground.handle()));
    CHECK(hit->point.z == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(hit->normal.z == doctest::Approx(1.0f));
    CHECK(hit->fraction == doctest::Approx(0.5f).epsilon(0.01));
    CHECK_FALSE(scene.physics()->raycast({0, 0, 5}, {0, 0, 1}));
    const auto side = scene.physics()->raycast({0, -40, 1}, {0, 40, 1});
    CHECK_FALSE(side); // atravessa o personagem e não acha nada
}

TEST_CASE("colisores, corpos e gravidade são salvos na cena") {
    Scene scene;
    scene.physicsSettings().gravity = {0.0f, 0.0f, -9.8f};
    Entity ball = scene.createEntity("Bola");
    SphereColliderComponent sphere;
    sphere.radius = 0.75f;
    sphere.restitution = 0.6f;
    sphere.offset = {0, 0, 0.2f};
    ball.add<SphereColliderComponent>(sphere);
    CapsuleColliderComponent capsule;
    capsule.height = 2.5f;
    ball.add<CapsuleColliderComponent>(capsule);
    RigidBodyComponent body;
    body.type = BodyType::Kinematic;
    body.mass = 3.0f;
    body.lockRotation = true;
    body.lockDepth = true;
    ball.add<RigidBodyComponent>(body);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    CHECK(loaded.physicsSettings().gravity.z == doctest::Approx(-9.8f));
    Entity read = loaded.findByName("Bola");
    REQUIRE(read);
    CHECK(read.get<SphereColliderComponent>().radius == doctest::Approx(0.75f));
    CHECK(read.get<SphereColliderComponent>().restitution == doctest::Approx(0.6f));
    CHECK(read.get<SphereColliderComponent>().offset.z == doctest::Approx(0.2f));
    CHECK(read.get<CapsuleColliderComponent>().height == doctest::Approx(2.5f));
    CHECK(read.get<RigidBodyComponent>().type == BodyType::Kinematic);
    CHECK(read.get<RigidBodyComponent>().lockRotation);
    CHECK(read.get<RigidBodyComponent>().lockDepth);
    CHECK(read.get<RigidBodyComponent>().mass == doctest::Approx(3.0f));
}

TEST_CASE("plataforma cinemática sobe e anda levando o personagem") {
    Scene scene;
    Entity platform = addStatic(scene, "Plataforma", {0, 0, 1.75f}, {4, 4, 0.5f});
    RigidBodyComponent body;
    body.type = BodyType::Kinematic;
    platform.add<RigidBodyComponent>(body);
    Entity player = addPlayer(scene, {0, 0, 2.1f});
    scene.beginPlay();
    run(scene, 30); // assenta na plataforma
    REQUIRE(player.get<CharacterStateComponent>().grounded);
    const glm::vec3 start = player.get<TransformComponent>().position;

    // Como um script faria: anda 2 m/s em X, 1 m/s em Y e sobe 1 m/s, por 1 s.
    for (int i = 0; i < 60; ++i) {
        auto& p = platform.get<TransformComponent>().position;
        p += glm::vec3(2.0f, 1.0f, 1.0f) * kDt;
        run(scene, 1);
    }
    const glm::vec3 end = player.get<TransformComponent>().position;
    CHECK(end.x - start.x == doctest::Approx(2.0f).epsilon(0.08));
    CHECK(end.y - start.y == doctest::Approx(1.0f).epsilon(0.08));
    CHECK(player.get<CharacterStateComponent>().grounded);
    const float top = platform.get<TransformComponent>().position.z + 0.25f;
    CHECK(std::abs(end.z - top) < 0.06f);
}

TEST_CASE("scripts mexem em corpos dinâmicos (velocidade e impulso em 3D)") {
    Scene scene;
    scene.physicsSettings().gravity = {0, 0, 0};
    Entity crate = addCrate(scene, {0, 0, 0}, 2.0f);
    scene.beginPlay();
    run(scene, 1);
    PhysicsWorld& physics = *scene.physics();
    CHECK(physics.setVelocity(crate.handle(), {1, 2, 3}));
    CHECK(physics.velocity(crate.handle())->z == doctest::Approx(3.0f));
    CHECK(physics.applyImpulse(crate.handle(), {0, 0, 2})); // 2 N·s em 2 kg = +1 m/s
    CHECK(physics.velocity(crate.handle())->z == doctest::Approx(4.0f));
    run(scene, 60);
    CHECK(crate.get<TransformComponent>().position.y == doctest::Approx(2.0f).epsilon(0.05));
    physics.setGravity({0, 0, -10});
    CHECK(physics.gravity().z == doctest::Approx(-10.0f));
}

TEST_CASE("física aguenta valores absurdos sem travar") {
    Scene scene;
    const float bad[] = {0.0f, -1.0f, 1e30f, -1e30f};
    int n = 0;
    for (const float v : bad) {
        for (int kind = 0; kind < 3; ++kind) {
            Entity e = scene.createEntity("Coisa " + std::to_string(n++));
            auto& t = e.get<TransformComponent>();
            t.position = {static_cast<float>(n) * 3.0f, 0.0f, 5.0f};
            t.scale = glm::vec3(kind == 0 ? v : 1.0f);
            RigidBodyComponent body;
            body.type = BodyType::Dynamic;
            body.mass = v;
            body.gravityScale = v;
            body.linearDamping = v;
            body.angularDamping = v;
            e.add<RigidBodyComponent>(body);
            if (kind == 0) {
                BoxColliderComponent box;
                box.size = glm::vec3(v);
                box.friction = v;
                box.restitution = v;
                e.add<BoxColliderComponent>(box);
            } else if (kind == 1) {
                SphereColliderComponent sphere;
                sphere.radius = v;
                e.add<SphereColliderComponent>(sphere);
            } else {
                CapsuleColliderComponent capsule;
                capsule.radius = v;
                capsule.height = v;
                e.add<CapsuleColliderComponent>(capsule);
            }
        }
    }
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const float v : {nan, 1e30f, -1.0f}) {
        Entity hero = scene.createEntity("Herói");
        hero.get<TransformComponent>().position = {0.0f, 4.0f, 2.0f};
        CharacterControllerComponent controller;
        controller.mass = v;
        controller.gravity = v;
        controller.stepHeight = v;
        controller.maxSlope = v;
        hero.add<CharacterControllerComponent>(controller);
        CapsuleColliderComponent capsule;
        capsule.radius = v;
        capsule.height = v;
        hero.add<CapsuleColliderComponent>(capsule);
    }
    scene.beginPlay();
    PlayerInput input;
    input.moveX = 1.0f;
    for (int i = 0; i < 30; ++i) {
        scene.update(1.0f / 60.0f, input);
        scene.fixedUpdate(1.0f / 60.0f);
    }
    for (auto [e, t] : scene.registry().view<TransformComponent>().each()) {
        CHECK(std::isfinite(t.position.x + t.position.y + t.position.z));
    }
    scene.endPlay();
}
