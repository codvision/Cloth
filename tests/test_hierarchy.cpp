#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/SceneSerializer.h"

#include <doctest/doctest.h>

using namespace izi;

namespace {
bool near(const glm::vec3& a, const glm::vec3& b) {
    return glm::length(a - b) < 1e-4f;
}
} // namespace

TEST_CASE("filho segue o pai e mantém a posição no mundo ao ser ligado") {
    Scene scene;
    Entity parent = scene.createEntity("Pai");
    parent.get<TransformComponent>().position = {10, 0, 0};
    parent.get<TransformComponent>().scale = {2, 2, 2};
    Entity child = scene.createEntity("Filho");
    child.get<TransformComponent>().position = {12, 2, 0};

    REQUIRE(scene.setParent(child, parent));
    CHECK(near(scene.worldPosition(child.handle()), {12, 2, 0})); // não se mexeu
    CHECK(near(child.get<TransformComponent>().position, {1, 1, 0})); // local ao pai (escala 2)

    parent.get<TransformComponent>().position = {0, 5, 0};
    CHECK(near(scene.worldPosition(child.handle()), {2, 7, 0}));

    REQUIRE(scene.setParent(child, {}));
    CHECK(near(child.get<TransformComponent>().position, {2, 7, 0}));
    const bool noParent = scene.parentOf(child.handle()) == entt::null;
    CHECK(noParent);
}

TEST_CASE("rotação do pai é composta e desfeita sem erro") {
    Scene scene;
    Entity parent = scene.createEntity("Pai");
    parent.get<TransformComponent>().rotation = {0, 0, 90};
    Entity child = scene.createEntity("Filho");
    child.get<TransformComponent>().position = {0, 3, 0};
    child.get<TransformComponent>().rotation = {0, 0, 30};
    REQUIRE(scene.setParent(child, parent));
    CHECK(child.get<TransformComponent>().rotation.z == doctest::Approx(-60.0f));
    CHECK(near(scene.worldPosition(child.handle()), {0, 3, 0}));
}

TEST_CASE("ciclos e personagens com pai são recusados") {
    Scene scene;
    Entity a = scene.createEntity("A");
    Entity b = scene.createEntity("B");
    Entity c = scene.createEntity("C");
    REQUIRE(scene.setParent(b, a));
    REQUIRE(scene.setParent(c, b));
    CHECK_FALSE(scene.setParent(a, c)); // A -> C -> B -> A
    CHECK_FALSE(scene.setParent(a, a));
    CHECK(scene.isAncestor(a.handle(), c.handle()));

    Entity hero = scene.createEntity("Herói");
    hero.add<CharacterControllerComponent>();
    CHECK_FALSE(scene.setParent(hero, a));
}

TEST_CASE("excluir o pai exclui os filhos; ordem: filhos depois do pai") {
    Scene scene;
    Entity a = scene.createEntity("A");
    Entity other = scene.createEntity("Outra");
    Entity b = scene.createEntity("B");
    Entity c = scene.createEntity("C");
    scene.setParent(b, a);
    scene.setParent(c, b);
    const auto& order = scene.entities();
    REQUIRE(order.size() == 4);
    CHECK((order[0] == a.handle()));
    CHECK((order[1] == b.handle()));
    CHECK((order[2] == c.handle()));
    CHECK((order[3] == other.handle()));

    scene.destroyEntity(a);
    CHECK(scene.entityCount() == 1);
    CHECK(scene.findByName("Outra"));
}

TEST_CASE("duplicar copia a subárvore com novos UUIDs") {
    Scene scene;
    Entity a = scene.createEntity("Poste");
    Entity lamp = scene.createEntity("Lâmpada");
    scene.setParent(lamp, a);
    Entity after = scene.createEntity("Depois");

    Entity copy = scene.duplicateEntity(a);
    CHECK(copy.name() == "Poste (cópia)");
    CHECK(scene.entityCount() == 5);
    const auto children = scene.childrenOf(copy.handle());
    REQUIRE(children.size() == 1);
    CHECK(scene.wrap(children[0]).name() == "Lâmpada");
    CHECK((children[0] != lamp.handle()));
    // Cópia logo depois da subárvore original, antes de "Depois".
    const auto& order = scene.entities();
    CHECK((order[2] == copy.handle()));
    CHECK((order.back() == after.handle()));
}

TEST_CASE("hierarquia sobrevive a salvar e carregar") {
    Scene scene;
    Entity a = scene.createEntity("A");
    Entity b = scene.createEntity("B");
    scene.setParent(b, a);
    const std::string text = SceneSerializer::toString(scene);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, text));
    Entity la = loaded.findByName("A");
    Entity lb = loaded.findByName("B");
    const bool linked = loaded.parentOf(lb.handle()) == la.handle();
    CHECK(linked);
    CHECK(SceneSerializer::toString(loaded) == text);
}

TEST_CASE("prefab: instanciar cria cópias independentes com referências refeitas") {
    Scene scene;
    Entity root = scene.createEntity("Casa");
    Entity door = scene.createEntity("Porta");
    scene.setParent(door, root);
    Entity cam = scene.createEntity("Câmera da casa");
    scene.setParent(cam, root);
    CameraComponent camera;
    camera.target = door.id();
    cam.add<CameraComponent>(camera);

    const entt::entity roots[] = {root.handle()};
    const std::string prefab = SceneSerializer::entitiesToString(scene, roots);

    Scene other;
    std::string error;
    const auto created = SceneSerializer::instantiate(other, prefab, &error);
    REQUIRE_MESSAGE(created.size() == 1, error);
    CHECK(other.entityCount() == 3);
    Entity newDoor = other.findByName("Porta");
    CHECK(newDoor.id() != door.id());
    const bool linked = other.parentOf(newDoor.handle()) == created[0].handle();
    CHECK(linked);
    CHECK(other.findByName("Câmera da casa").get<CameraComponent>().target == newDoor.id());

    // Instanciar duas vezes na mesma cena não repete UUIDs.
    SceneSerializer::instantiate(other, prefab);
    CHECK(other.entityCount() == 6);

    CHECK(SceneSerializer::instantiate(other, "{\"format\": \"izi-scene\"}", &error).empty());
    CHECK(other.entityCount() == 6);
}

TEST_CASE("arquivo com ciclo de pais carrega sem travar e quebra o ciclo") {
    const char* text = R"({"format":"izi-scene","version":2,"entities":[
        {"id":"00000000000000a1","name":"A","parent":"00000000000000b2"},
        {"id":"00000000000000b2","name":"B","parent":"00000000000000a1"},
        {"id":"00000000000000c3","name":"C","parent":"00000000000000c3"},
        {"id":"00000000000000d4","name":"D","parent":"00000000000000b2"}]})";
    Scene scene;
    REQUIRE(SceneSerializer::fromString(scene, text));
    Entity a = scene.findByName("A");
    Entity b = scene.findByName("B");
    Entity c = scene.findByName("C");
    Entity d = scene.findByName("D");
    REQUIRE((a && b && c && d));
    CHECK((scene.parentOf(c.handle()) == entt::null)); // pai de si mesmo
    // Um dos dois do ciclo vira raiz; D continua filho de B.
    CHECK((scene.parentOf(a.handle()) == entt::null) != (scene.parentOf(b.handle()) == entt::null));
    CHECK(scene.parentOf(d.handle()) == b.handle());
    scene.duplicateEntity(a); // recursões pela hierarquia terminam
    scene.destroyEntity(a);
    CHECK_FALSE(d.valid()); // D era neto de A

    const char* prefab = R"({"format":"izi-prefab","version":2,"entities":[
        {"id":"00000000000000a1","name":"P","parent":"00000000000000b2"},
        {"id":"00000000000000b2","name":"Q","parent":"00000000000000a1"}]})";
    const auto roots = SceneSerializer::instantiate(scene, prefab);
    CHECK(roots.size() == 1);
}
