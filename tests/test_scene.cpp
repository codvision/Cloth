#include <doctest/doctest.h>

#include <izi/scene/Scene.h>
#include <izi/scene/SceneTemplates.h>

using namespace izi;

TEST_CASE("Criar, achar e destruir entidades") {
    Scene scene;
    Entity a = scene.createEntity("A");
    Entity b = scene.createEntity("B");
    CHECK(scene.entityCount() == 2);
    CHECK(a.has<TransformComponent>());
    CHECK(scene.findById(a.id()) == a);
    CHECK(scene.findByName("B") == b);

    const UUID removed = a.id();
    scene.destroyEntity(a);
    CHECK(scene.entityCount() == 1);
    CHECK_FALSE(scene.findById(removed));
    CHECK(scene.entities().front() == b.handle());
}

TEST_CASE("UUID repetido gera um novo em vez de corromper o índice") {
    Scene scene;
    Entity a = scene.createEntity("A");
    Entity b = scene.createEntity("B", a.id());
    CHECK(a.id() != b.id());
    CHECK(scene.findById(a.id()) == a);
}

TEST_CASE("Duplicar copia componentes e entra logo após a original") {
    Scene scene;
    Entity first = scene.createEntity("Primeira");
    Entity source = scene.createEntity("Caixa");
    scene.createEntity("Última");
    source.get<TransformComponent>().position = {1, 2, 3};
    source.add<MeshRendererComponent>(MeshRendererComponent{"sphere", {1, 0, 0, 1}});

    Entity copy = scene.duplicateEntity(source);
    REQUIRE(copy);
    CHECK(copy.id() != source.id());
    CHECK(copy.name() == "Caixa (cópia)");
    CHECK(copy.get<TransformComponent>().position == glm::vec3(1, 2, 3));
    CHECK(copy.get<MeshRendererComponent>().mesh == "sphere");
    REQUIRE(scene.entities().size() == 4);
    CHECK(scene.entities()[0] == first.handle());
    CHECK(scene.entities()[2] == copy.handle());
}

TEST_CASE("Cena de demonstração tem jogador e câmera apontando para ele") {
    Scene scene;
    buildDemoScene(scene);
    Entity player = scene.findByName("Jogador");
    Entity camera = scene.findByName("Câmera");
    REQUIRE(player);
    REQUIRE(camera);
    CHECK(camera.get<SideCameraComponent>().target == player.id());
    CHECK(scene.activeCamera().has_value());
}

TEST_CASE("endPlay remove o estado de execução") {
    Scene scene;
    buildStarterScene(scene);
    scene.beginPlay();
    CHECK(scene.isPlaying());
    CHECK_FALSE(scene.registry().view<CharacterStateComponent>().empty());
    scene.endPlay();
    CHECK_FALSE(scene.isPlaying());
    CHECK(scene.registry().view<CharacterStateComponent>().empty());
}
