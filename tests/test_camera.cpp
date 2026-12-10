#include <doctest/doctest.h>

#include <izi/geometry/Spline.h>
#include <izi/scene/CameraRig.h>
#include <izi/scene/Scene.h>
#include <izi/scene/Systems.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace izi;

namespace {

constexpr float kDt = 1.0f / 60.0f;

CameraFollow still() {
    CameraFollow follow;
    follow.handheld = 0.0f;
    return follow;
}

glm::vec3 forwardOf(const CameraRig& rig) {
    return rig.rotation() * glm::vec3(0, 0, -1);
}

} // namespace

TEST_CASE("Enquadramento padrão: vista lateral olhando para +Y, um pouco de cima") {
    CameraRig rig;
    CameraShot shot;
    rig.reset(shot, still(), {});
    const glm::vec3 forward = forwardOf(rig);
    CHECK(forward.y > 0.9f);
    CHECK(forward.z < 0.0f); // olha para baixo (pitch)
    CHECK(rig.position().y < -5.0f); // a câmera fica na frente da cena (-Y)
    CHECK(rig.position().z > shot.framing.aimHeight);
    CHECK(rig.yaw() == doctest::Approx(0.0f).epsilon(0.01));
    // +X da cena é a direita da tela.
    const glm::vec3 right = rig.rotation() * glm::vec3(1, 0, 0);
    CHECK(right.x > 0.99f);
}

TEST_CASE("Yaw gira a câmera em torno de Z") {
    CameraRig rig;
    CameraShot shot;
    shot.framing.yaw = 90.0f;
    rig.reset(shot, still(), {});
    CHECK(forwardOf(rig).x < -0.9f);
    CHECK(rig.yaw() == doctest::Approx(90.0f).epsilon(0.01));
    CHECK(glm::dot(cameraRight(90.0f), glm::vec3(0, 1, 0)) == doctest::Approx(1.0f));
}

TEST_CASE("Zona morta: passos pequenos não mexem a câmera, grandes sim") {
    CameraRig rig;
    CameraShot shot;
    shot.framing.lookAhead = 0.0f;
    const CameraFollow follow = still();
    rig.reset(shot, follow, {});
    const glm::vec3 start = rig.position();
    for (int i = 0; i < 300; ++i) {
        rig.update(shot, follow, {{0.5f, 0, 0}, {}, true}, kDt);
    }
    CHECK(rig.position().x == doctest::Approx(start.x));
    for (int i = 0; i < 600; ++i) {
        rig.update(shot, follow, {{10, 0, 0}, {}, true}, kDt);
    }
    CHECK(rig.position().x == doctest::Approx(10.0f - follow.deadZone.x).epsilon(0.01));
}

TEST_CASE("Pulos não sacodem a câmera; subir num degrau sim") {
    CameraRig rig;
    CameraShot shot;
    const CameraFollow follow = still();
    rig.reset(shot, follow, {});
    const float startZ = rig.position().z;
    for (int i = 0; i < 120; ++i) {
        rig.update(shot, follow, {{0, 0, 0.6f}, {}, false}, kDt); // no ar, dentro da zona morta
    }
    CHECK(rig.position().z == doctest::Approx(startZ));
    for (int i = 0; i < 600; ++i) {
        rig.update(shot, follow, {{0, 0, 0.6f}, {}, true}, kDt); // no chão, 60 cm acima
    }
    CHECK(rig.position().z == doctest::Approx(startZ + 0.6f).epsilon(0.01));
}

TEST_CASE("Profundidade: a câmera acompanha só em parte (o personagem fica menor)") {
    CameraRig rig;
    CameraShot shot;
    shot.framing.depthFollow = 0.5f;
    shot.framing.aimInfluence = 1.0f;
    const CameraFollow follow = still();
    rig.reset(shot, follow, {});
    const glm::vec3 start = rig.position();
    for (int i = 0; i < 900; ++i) {
        rig.update(shot, follow, {{0, 6, 0}, {}, true}, kDt);
    }
    CHECK(rig.position().y - start.y == doctest::Approx(3.0f).epsilon(0.02));
    // Continua mirando o alvo.
    const glm::vec3 aim{0, 6, shot.framing.aimHeight};
    CHECK(glm::dot(forwardOf(rig), glm::normalize(aim - rig.position())) > 0.999f);
}

TEST_CASE("Antecipa o lado para onde o alvo corre") {
    CameraRig rig;
    CameraShot shot;
    const CameraFollow follow = still();
    rig.reset(shot, follow, {});
    for (int i = 0; i < 600; ++i) {
        rig.update(shot, follow, {{0, 0, 0}, {-5, 0, 0}, true}, kDt);
    }
    CHECK(rig.position().x < -1.0f);
}

TEST_CASE("Câmera fixa fica parada e olha para o alvo") {
    CameraRig rig;
    CameraShot shot;
    shot.id = 7;
    shot.mode = CameraMode::Fixed;
    shot.fixedPosition = {4, -6, 3};
    shot.blendTime = 0.0f;
    const CameraFollow follow = still();
    rig.reset(shot, follow, {});
    for (int i = 0; i < 300; ++i) {
        rig.update(shot, follow, {{-2, 1, 0}, {}, true}, kDt);
    }
    CHECK(glm::distance(rig.position(), shot.fixedPosition) < 1e-4f);
    const glm::vec3 toFocus = glm::normalize(rig.focus() + glm::vec3(0, 0, shot.framing.aimHeight) - rig.position());
    CHECK(glm::dot(forwardOf(rig), toFocus) > 0.995f);
}

TEST_CASE("Trilho: a câmera corre no segmento, no ponto mais perto do alvo") {
    CameraRig rig;
    CameraShot shot;
    shot.mode = CameraMode::Rail;
    shot.rail = {{-10, -8, 2}, {10, -8, 2}};
    shot.framing.lookAhead = 0.0f;
    CameraFollow follow = still();
    follow.deadZone = {0, 0};
    rig.reset(shot, follow, {{3, 0, 0}, {}, true});
    CHECK(rig.position().x == doctest::Approx(3.0f).epsilon(0.01));
    CHECK(rig.position().y == doctest::Approx(-8.0f));
    rig.reset(shot, follow, {{30, 0, 0}, {}, true});
    CHECK(rig.position().x == doctest::Approx(10.0f)); // preso na ponta
}

TEST_CASE("Troca de tomada mistura suavemente no tempo pedido") {
    CameraRig rig;
    CameraShot wide;
    const CameraFollow follow = still();
    rig.reset(wide, follow, {});
    const glm::vec3 from = rig.position();

    CameraShot close = wide;
    close.id = 42;
    close.framing.distance = 4.0f;
    close.blendTime = 1.0f;
    rig.update(close, follow, {}, kDt);
    CHECK(rig.blending());
    CHECK(glm::distance(rig.position(), from) < 0.05f); // começa onde estava: sem corte seco
    for (int i = 0; i < 30; ++i) {
        rig.update(close, follow, {}, kDt);
    }
    const float midway = glm::distance(rig.position(), from);
    CHECK(midway > 0.5f);
    for (int i = 0; i < 60; ++i) {
        rig.update(close, follow, {}, kDt);
    }
    CHECK_FALSE(rig.blending());
    CameraRig reference;
    reference.reset(close, follow, {});
    CHECK(glm::distance(rig.position(), reference.position()) < 0.05f);
}

TEST_CASE("Balanço de mão mexe só a rotação, pouco") {
    CameraRig rig;
    CameraShot shot;
    CameraFollow follow;
    follow.handheld = 0.5f;
    rig.reset(shot, follow, {});
    const glm::vec3 eye = rig.position();
    const glm::vec3 forward = forwardOf(rig);
    float maxAngle = 0.0f;
    for (int i = 0; i < 600; ++i) {
        rig.update(shot, follow, {}, kDt);
        maxAngle = std::max(maxAngle, glm::degrees(std::acos(std::min(1.0f, glm::dot(forwardOf(rig), forward)))));
    }
    CHECK(glm::distance(rig.position(), eye) < 1e-4f);
    CHECK(maxAngle > 0.1f);
    CHECK(maxAngle < 1.0f);
}

TEST_CASE("Zonas de câmera: a de maior prioridade vale e a câmera troca de tomada") {
    Scene scene;
    Entity player = scene.createEntity("Jogador");
    Entity camera = scene.createEntity("Câmera");
    CameraComponent component;
    component.target = player.id();
    camera.add<CameraComponent>(component);

    Entity wide = scene.createEntity("Zona larga");
    wide.get<TransformComponent>().position = {10, 0, 0};
    CameraZoneComponent wideZone;
    wideZone.size = {10, 10, 10};
    wideZone.framing.distance = 15.0f;
    wide.add<CameraZoneComponent>(wideZone);

    Entity fixed = scene.createEntity("Zona fixa");
    fixed.get<TransformComponent>().position = {12, 0, 0};
    CameraZoneComponent fixedZone;
    fixedZone.size = {2, 2, 4};
    fixedZone.priority = 1;
    fixedZone.mode = CameraMode::Fixed;
    fixedZone.fixedPosition = {0, -5, 2}; // local: (12, -5, 2) no mundo
    fixed.add<CameraZoneComponent>(fixedZone);

    CHECK(static_cast<bool>(systems::findCameraZone(scene, {0, 0, 0}) == entt::null));
    CHECK(static_cast<bool>(systems::findCameraZone(scene, {8, 0, 0}) == wide.handle()));
    CHECK(static_cast<bool>(systems::findCameraZone(scene, {12, 0, 0}) == fixed.handle()));
    // Folga na borda da zona atual.
    CHECK(static_cast<bool>(systems::findCameraZone(scene, {13.2f, 0, 0}, fixed.handle()) == fixed.handle()));
    CHECK(static_cast<bool>(systems::findCameraZone(scene, {13.2f, 0, 0}) == wide.handle()));

    player.get<TransformComponent>().position = {12, 0, 0};
    scene.beginPlay();
    for (int i = 0; i < 200; ++i) {
        scene.lateUpdate(kDt, 1.0f);
    }
    const auto data = scene.activeCamera();
    REQUIRE(data);
    CHECK(glm::distance(data->position, glm::vec3(12, -5, 2)) < 0.01f);
}

TEST_CASE("Prévia no editor: a câmera mostra o enquadramento inicial") {
    Scene scene;
    Entity player = scene.createEntity("Jogador");
    player.get<TransformComponent>().position = {5, 2, 0};
    Entity camera = scene.createEntity("Câmera");
    CameraComponent component;
    component.target = player.id();
    camera.add<CameraComponent>(component);
    const auto data = scene.activeCamera();
    REQUIRE(data);
    CHECK(data->position.x == doctest::Approx(5.0f));
    CHECK(data->position.y < 2.0f - 5.0f);
    CHECK(scene.cameraYaw() == doctest::Approx(0.0f));
}

TEST_CASE("Controle segue o ângulo da tomada, não a lente que gira atrás do alvo") {
    CameraRig rig;
    CameraShot shot;
    shot.id = 7;
    shot.mode = CameraMode::Fixed;
    shot.anchor = glm::vec3(0, 0, 0);
    shot.fixedPosition = {-4, -9, 4}; // canto da frente, à esquerda: olha um pouco para a direita
    CameraTarget target;
    rig.reset(shot, still(), target);
    const float yaw = rig.controlYaw();
    CHECK(yaw == doctest::Approx(glm::degrees(std::atan2(-4.0f, 9.0f))).epsilon(0.01));

    // O alvo corre para a direita: a lente gira para acompanhar, o controle não.
    for (int i = 0; i < 120; ++i) {
        target.position.x += 0.08f;
        rig.update(shot, still(), target, kDt);
    }
    CHECK(std::abs(rig.yaw() - yaw) > 10.0f);
    CHECK(rig.controlYaw() == doctest::Approx(yaw));

    // Seguir: o controle é o yaw do enquadramento.
    CameraShot follow;
    follow.id = 8;
    follow.framing.yaw = 15.0f;
    follow.framing.aimInfluence = 1.0f;
    rig.update(follow, still(), target, kDt);
    CHECK(rig.controlYaw() == doctest::Approx(15.0f));
}

TEST_CASE("Câmera não atravessa paredes: chega na hora e volta devagar") {
    Scene scene;
    Entity player = scene.createEntity("Jogador");
    Entity camera = scene.createEntity("Câmera");
    CameraComponent component;
    component.target = player.id();
    component.follow.handheld = 0.0f;
    camera.add<CameraComponent>(component);
    // Parede entre o alvo (y = 0) e a lente (y ~ -8,4).
    Entity wall = scene.createEntity("Parede");
    wall.get<TransformComponent>().position = {0, -4, 2};
    wall.get<TransformComponent>().scale = {20, 0.5f, 10};
    wall.add<BoxColliderComponent>();
    wall.add<MeshRendererComponent>();
    // Limite invisível da fase (colisor sem malha) mais perto da lente: não conta.
    Entity limit = scene.createEntity("Limite invisível");
    limit.get<TransformComponent>().position = {0, -6, 1.5f};
    limit.get<TransformComponent>().scale = {20, 0.5f, 3};
    limit.add<BoxColliderComponent>();
    scene.beginPlay();
    scene.fixedUpdate(kDt);
    scene.lateUpdate(kDt, 1.0f);

    auto data = scene.activeCamera();
    REQUIRE(data);
    const glm::vec3 aim{0, 0, component.framing.aimHeight};
    const float blocked = glm::distance(data->position, aim);
    CHECK(blocked < 4.0f);       // na frente da parede (que começa em y = -3,75)
    CHECK(data->position.y > -3.75f);
    CHECK(data->hasSubject);

    // Parede some: a câmera volta para a distância da tomada aos poucos.
    scene.destroyEntity(wall);
    scene.fixedUpdate(kDt);
    scene.lateUpdate(kDt, 1.0f);
    data = scene.activeCamera();
    const float oneFrame = glm::distance(data->position, aim);
    CHECK(oneFrame > blocked);
    CHECK(oneFrame < blocked + 1.0f);
    for (int i = 0; i < 240; ++i) {
        scene.fixedUpdate(kDt);
        scene.lateUpdate(kDt, 1.0f);
    }
    data = scene.activeCamera();
    CHECK(glm::distance(data->position, aim) == doctest::Approx(component.framing.distance).epsilon(0.05));
    CHECK(data->position.y < -6.0f); // passou do limite invisível

    // Desligado: atravessa.
    scene.endPlay();
    camera.get<CameraComponent>().follow.avoidWalls = false;
    Entity again = scene.createEntity("Parede 2");
    again.get<TransformComponent>().position = {0, -4, 2};
    again.get<TransformComponent>().scale = {20, 0.5f, 10};
    again.add<BoxColliderComponent>();
    again.add<MeshRendererComponent>();
    scene.beginPlay();
    scene.fixedUpdate(kDt);
    scene.lateUpdate(kDt, 1.0f);
    CHECK(scene.activeCamera()->position.y < -6.0f);
}

TEST_CASE("Spline: passa pelos pontos, dois pontos dão reta, medidas ao longo da linha") {
    const std::vector<glm::vec3> points{{0, 0, 0}, {4, 2, 0}, {8, 0, 1}};
    const auto line = spline::sample(points, 8);
    REQUIRE(line.size() == 17);
    CHECK(glm::distance(line.front(), points[0]) < 1e-5f);
    CHECK(glm::distance(line[8], points[1]) < 1e-5f);
    CHECK(glm::distance(line.back(), points[2]) < 1e-5f);
    // A curva é suave: entre os pontos passa acima da reta que liga 0 e 2.
    CHECK(line[4].y > 1.0f);

    const auto straight = spline::sample({{0, 0, 0}, {10, 0, 0}}, 4);
    for (const glm::vec3& p : straight) {
        CHECK(p.y == doctest::Approx(0.0f));
        CHECK(p.z == doctest::Approx(0.0f));
    }
    CHECK(spline::length(straight) == doctest::Approx(10.0f));
    CHECK(spline::sample({{1, 2, 3}}).size() == 1);
    CHECK(spline::sample({}).empty());

    const auto near = spline::closest(straight, {3, 5, 0});
    CHECK(near.point.x == doctest::Approx(3.0f));
    CHECK(near.along == doctest::Approx(3.0f));
    CHECK(spline::at(straight, 7.5f).x == doctest::Approx(7.5f));
    CHECK(spline::at(straight, -2.0f).x == doctest::Approx(0.0f));
    CHECK(spline::at(straight, 99.0f).x == doctest::Approx(10.0f));
}

TEST_CASE("Trilho em curva: a câmera segue a curva e anda suave atrás do alvo") {
    CameraRig rig;
    CameraShot shot;
    shot.mode = CameraMode::Rail;
    shot.rail = spline::sample({{-10, -8, 2}, {0, -6, 3}, {10, -8, 2}});
    shot.framing.lookAhead = 0.0f;
    CameraFollow follow = still();
    follow.deadZone = {0, 0};
    rig.reset(shot, follow, {{0, 0, 0}, {}, true});
    CHECK(rig.position().y == doctest::Approx(-6.0f).epsilon(0.02));
    CHECK(rig.position().z == doctest::Approx(3.0f).epsilon(0.02));

    // O alvo pula para a ponta: a câmera não corta, desliza pelo trilho.
    const float before = rig.railAlong();
    rig.update(shot, follow, {{10, 0, 0}, {}, true}, kDt);
    const float step = rig.railAlong() - before;
    CHECK(step > 0.0f);
    CHECK(step < 2.0f);
    for (int i = 0; i < 600; ++i) {
        rig.update(shot, follow, {{10, 0, 0}, {}, true}, kDt);
    }
    CHECK(glm::distance(rig.position(), glm::vec3(10, -8, 2)) < 0.05f);
}

TEST_CASE("Tremor mexe a câmera e some no tempo pedido") {
    CameraRig rig;
    CameraShot shot;
    const CameraFollow follow = still();
    rig.reset(shot, follow, {});
    const glm::vec3 forward = forwardOf(rig);
    const glm::vec3 eye = rig.position();
    rig.shake(1.0f, 0.5f);
    float maxAngle = 0.0f;
    for (int i = 0; i < 20; ++i) {
        rig.update(shot, follow, {}, kDt);
        maxAngle = std::max(maxAngle, glm::degrees(std::acos(std::min(1.0f, glm::dot(forwardOf(rig), forward)))));
    }
    CHECK(maxAngle > 0.3f);
    CHECK(maxAngle < 4.0f);
    for (int i = 0; i < 30; ++i) {
        rig.update(shot, follow, {}, kDt);
    }
    CHECK(glm::dot(forwardOf(rig), forward) > 0.99999f);
    CHECK(glm::distance(rig.position(), eye) < 1e-4f);
}

TEST_CASE("Zona só por script não é escolhida pela posição do alvo") {
    Scene scene;
    Entity zone = scene.createEntity("Zona");
    CameraZoneComponent component;
    component.size = {10, 10, 10};
    component.scriptOnly = true;
    zone.add<CameraZoneComponent>(component);
    CHECK(static_cast<bool>(systems::findCameraZone(scene, {0, 0, 0}) == entt::null));
    zone.get<CameraZoneComponent>().scriptOnly = false;
    CHECK(static_cast<bool>(systems::findCameraZone(scene, {0, 0, 0}) == zone.handle()));
}
