#include <doctest/doctest.h>

#include <izi/physics/PhysicsWorld.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>

#include <glm/geometric.hpp>

#include <cmath>
#include <vector>

using namespace izi;

// Juntas (Jolt): pêndulos, dobradiças com limite e motor, cordas, pontes e quebra.

namespace {

constexpr float kDt = 1.0f / 60.0f;

Entity addBox(Scene& scene, const char* name, glm::vec3 center, glm::vec3 size, float mass = 20.0f) {
    Entity e = scene.createEntity(name);
    auto& t = e.get<TransformComponent>();
    t.position = center;
    t.scale = size;
    e.add<BoxColliderComponent>();
    RigidBodyComponent body;
    body.mass = mass;
    body.angularDamping = 0.0f;
    body.linearDamping = 0.0f;
    e.add<RigidBodyComponent>(body);
    return e;
}

void run(Scene& scene, int frames) {
    for (int i = 0; i < frames; ++i) {
        scene.update(kDt, {});
        scene.fixedUpdate(kDt);
        scene.lateUpdate(kDt, 1.0f);
    }
}

glm::vec3 positionOf(Entity e) {
    return e.get<TransformComponent>().position;
}

} // namespace

TEST_CASE("bola presa no mundo vira pêndulo: balança sem se afastar do pivô") {
    Scene scene;
    Entity weight = addBox(scene, "Peso", {2, 0, 5}, glm::vec3(0.4f));
    JointComponent joint;
    joint.type = JointType::Point;
    joint.anchor = {-5, 0, 0}; // 2 m à esquerda (a escala 0,4 multiplica): pivô em (0, 0, 5)
    weight.add<JointComponent>(joint);
    scene.beginPlay();
    run(scene, 1);
    REQUIRE(scene.physics()->jointCount() == 1);
    const glm::vec3 pivot{0, 0, 5};
    float lowest = 5.0f;
    float leftmost = 2.0f;
    for (int i = 0; i < 90; ++i) {
        run(scene, 1);
        const glm::vec3 p = positionOf(weight);
        CHECK(glm::distance(p, pivot) == doctest::Approx(2.0f).epsilon(0.03));
        lowest = std::min(lowest, p.z);
        leftmost = std::min(leftmost, p.x);
    }
    CHECK(lowest < 3.2f);   // passou por baixo do pivô
    CHECK(leftmost < 0.0f); // e subiu do outro lado
    CHECK(weight.get<JointStateComponent>().force > 100.0f);
}

TEST_CASE("dobradiça com limite para no ângulo máximo e informa o ângulo") {
    Scene scene;
    // Tábua de 2 m presa no mundo pela ponta esquerda; o resto cai girando em Y.
    Entity plank = addBox(scene, "Tábua", {1, 0, 3}, {2, 0.4f, 0.1f});
    JointComponent joint;
    joint.anchor = {-0.5f, 0, 0}; // local: a ponta esquerda
    joint.axis = {0, 1, 0};
    joint.limitAngle = true;
    joint.minAngle = -30.0f;
    joint.maxAngle = 30.0f;
    plank.add<JointComponent>(joint);
    scene.beginPlay();
    run(scene, 120);
    const auto& state = plank.get<JointStateComponent>();
    CHECK(state.active);
    CHECK(std::abs(state.angle) == doctest::Approx(30.0f).epsilon(0.08));
    // A ponta esquerda continua no lugar; a direita desceu ~1 m (sen 30° × 2 m).
    const glm::vec3 center = positionOf(plank);
    CHECK(center.z == doctest::Approx(3.0f - 0.5f).epsilon(0.05));
    CHECK(center.x == doctest::Approx(std::cos(glm::radians(30.0f))).epsilon(0.05));
}

TEST_CASE("motor da dobradiça gira na velocidade pedida e o script pode mudar") {
    Scene scene;
    scene.physicsSettings().gravity = {0, 0, 0};
    Entity wheel = addBox(scene, "Roda", {0, 0, 2}, {2, 0.2f, 0.2f});
    JointComponent joint;
    joint.motorSpeed = 90.0f;
    joint.motorTorque = 100000.0f;
    wheel.add<JointComponent>(joint);
    scene.beginPlay();
    run(scene, 60);
    CHECK(wheel.get<JointStateComponent>().angle == doctest::Approx(90.0f).epsilon(0.1));
    // Velocidade 0 com força: trava onde está.
    wheel.get<JointComponent>().motorSpeed = 0.0f;
    run(scene, 2);
    const float stopped = wheel.get<JointStateComponent>().angle;
    run(scene, 30);
    CHECK(wheel.get<JointStateComponent>().angle == doctest::Approx(stopped).epsilon(0.02));
}

TEST_CASE("corda segura a caixa pendurada; força de quebra baixa arrebenta") {
    Scene scene;
    Entity strong = addBox(scene, "Forte", {0, 0, 2}, glm::vec3(1.0f));
    Entity weak = addBox(scene, "Fraca", {5, 0, 2}, glm::vec3(1.0f));
    JointComponent rope;
    rope.type = JointType::Distance;
    rope.anchor = {0, 0, 0.5f};          // topo da caixa
    rope.connectedAnchor = {0, 0, 2.5f}; // presa 2,5 m acima: pivô em z = 5
    rope.breakForce = 2000.0f;           // 20 kg × 20 m/s² = 400 N
    strong.add<JointComponent>(rope);
    rope.breakForce = 100.0f;
    weak.add<JointComponent>(rope);
    scene.beginPlay();
    run(scene, 60);
    CHECK(positionOf(strong).z == doctest::Approx(2.0f).epsilon(0.03));
    CHECK(strong.get<JointStateComponent>().distance == doctest::Approx(2.5f).epsilon(0.03));
    CHECK(strong.get<JointStateComponent>().force == doctest::Approx(400.0f).epsilon(0.2));
    CHECK_FALSE(strong.get<JointStateComponent>().broken);
    CHECK(weak.get<JointStateComponent>().broken);
    CHECK(positionOf(weak).z < 0.0f); // caiu
    CHECK(scene.physics()->jointCount() == 1);
}

TEST_CASE("ponte de tábuas presa nas duas pontas aguenta o próprio peso") {
    Scene scene;
    // 6 tábuas de 1 m (com folga de 5 cm) entre x = 0 e x = 6, presas umas nas outras.
    std::vector<Entity> planks;
    for (int i = 0; i < 6; ++i) {
        Entity plank = addBox(scene, "Tábua", {0.5f + static_cast<float>(i), 0, 2}, {0.95f, 1.0f, 0.1f}, 5.0f);
        JointComponent hinge;
        hinge.anchor = {-0.5f / 0.95f, 0, 0}; // ponta esquerda (local, dividido pela escala)
        if (i > 0) {
            hinge.connectedTo = planks.back().id();
        }
        plank.add<JointComponent>(hinge);
        planks.push_back(plank);
    }
    // A última tábua tem uma segunda junta numa entidade filha: a ponta direita no mundo.
    Entity end = scene.createEntity("Ponta");
    scene.setParent(end, planks.back());
    end.get<TransformComponent>().position = {0.5f / 0.95f, 0, 0};
    end.add<JointComponent>();
    scene.beginPlay();
    run(scene, 1);
    CHECK(scene.physics()->jointCount() == 7);
    run(scene, 180);
    for (const Entity& plank : planks) {
        CHECK(positionOf(plank).z > 1.0f); // cede um pouco no meio, mas não cai
        CHECK(plank.get<JointStateComponent>().active);
    }
    CHECK(end.get<JointStateComponent>().active);
    // Cortar a junta do meio derruba a metade de lá.
    planks[3].get<JointStateComponent>().broken = true;
    run(scene, 90);
    CHECK(positionOf(planks[2]).z < 1.0f); // as duas metades penduradas balançam
    CHECK(positionOf(planks[3]).z < 1.0f);
    CHECK(planks[3].get<JointStateComponent>().broken);
}

TEST_CASE("juntas sem corpo dinâmico ficam inativas; remover a junta solta o corpo") {
    Scene scene;
    Entity wall = scene.createEntity("Parede");
    wall.add<BoxColliderComponent>();
    wall.add<JointComponent>(); // estática presa no mundo: nada a fazer
    Entity crate = addBox(scene, "Caixa", {3, 0, 4}, glm::vec3(1.0f));
    crate.add<JointComponent>();
    scene.beginPlay();
    run(scene, 30);
    CHECK_FALSE(wall.get<JointStateComponent>().active);
    CHECK(crate.get<JointStateComponent>().active);
    CHECK(positionOf(crate).z == doctest::Approx(4.0f).epsilon(0.01)); // presa onde estava
    crate.remove<JointComponent>();
    run(scene, 30);
    CHECK(scene.physics()->jointCount() == 0);
    CHECK(positionOf(crate).z < 3.0f);
    scene.endPlay();
    CHECK_FALSE(crate.has<JointStateComponent>());
}

TEST_CASE("junta é salva, e cópias e prefabs prendem nas próprias cópias") {
    Scene scene;
    Entity root = scene.createEntity("Corrente");
    Entity a = addBox(scene, "A", {0, 0, 0}, glm::vec3(1.0f));
    Entity b = addBox(scene, "B", {0, 0, -1}, glm::vec3(1.0f));
    scene.setParent(a, root);
    scene.setParent(b, root);
    JointComponent joint;
    joint.type = JointType::Distance;
    joint.connectedTo = a.id();
    joint.anchor = {0, 0, 0.5f};
    joint.connectedAnchor = {0, 0, -0.5f};
    joint.limitAngle = true;
    joint.minAngle = -20.0f;
    joint.maxDistance = 1.5f;
    joint.spring = 2.0f;
    joint.breakForce = 5000.0f;
    joint.motorTorque = 10.0f;
    joint.collideConnected = true;
    b.add<JointComponent>(joint);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    Entity loadedB = loaded.findByName("B");
    REQUIRE(loadedB);
    const auto& read = loadedB.get<JointComponent>();
    CHECK(read.type == JointType::Distance);
    CHECK(read.connectedTo == a.id());
    CHECK(read.anchor.z == doctest::Approx(0.5f));
    CHECK(read.connectedAnchor.z == doctest::Approx(-0.5f));
    CHECK(read.limitAngle);
    CHECK(read.minAngle == doctest::Approx(-20.0f));
    CHECK(read.maxDistance == doctest::Approx(1.5f));
    CHECK(read.spring == doctest::Approx(2.0f));
    CHECK(read.breakForce == doctest::Approx(5000.0f));
    CHECK(read.motorTorque == doctest::Approx(10.0f));
    CHECK(read.collideConnected);

    // Duplicar a corrente: o B novo prende no A novo.
    Entity copy = scene.duplicateEntity(root);
    Entity copyA;
    Entity copyB;
    for (entt::entity child : scene.childrenOf(copy.handle())) {
        Entity e = scene.wrap(child);
        (e.name() == "A" ? copyA : copyB) = e;
    }
    REQUIRE(copyA);
    REQUIRE(copyB);
    CHECK(copyB.get<JointComponent>().connectedTo == copyA.id());

    // Instanciar como prefab também.
    const entt::entity roots[] = {root.handle()};
    const auto created = SceneSerializer::instantiate(scene, SceneSerializer::entitiesToString(scene, roots));
    REQUIRE(created.size() == 1);
    Entity instA;
    Entity instB;
    for (entt::entity child : scene.childrenOf(created[0].handle())) {
        Entity e = scene.wrap(child);
        (e.name() == "A" ? instA : instB) = e;
    }
    REQUIRE(instA);
    REQUIRE(instB);
    CHECK(instB.get<JointComponent>().connectedTo == instA.id());
}
