#include <doctest/doctest.h>

#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>

#include <filesystem>
#include <string>

using namespace izi;

namespace {

// Poste: raiz com malha e colisor, filho "Luz" com luz pontual.
Entity buildLamp(Scene& scene) {
    Entity post = scene.createEntity("Poste");
    MeshRendererComponent mesh;
    mesh.color = {0.2f, 0.2f, 0.2f, 1.0f};
    post.add<MeshRendererComponent>(mesh);
    post.add<BoxColliderComponent>();
    Entity light = scene.createEntity("Luz");
    PointLightComponent point;
    point.intensity = 5.0f;
    light.add<PointLightComponent>(point);
    light.get<TransformComponent>().position = {0, 0, 3};
    scene.setParent(light, post, false);
    return post;
}

Entity childNamed(Scene& scene, Entity parent, const char* name) {
    for (const entt::entity child : scene.childrenOf(parent.handle())) {
        if (scene.wrap(child).name() == name) {
            return scene.wrap(child);
        }
    }
    return {};
}

constexpr const char* kPath = "prefabs/poste.izprefab";

} // namespace

TEST_CASE("prefab ligado: mudar o prefab atualiza as instâncias e mantém o que cada uma mudou") {
    Scene scene;
    Entity original = buildLamp(scene);
    const std::string v1 = SceneSerializer::makePrefab(scene, original, kPath);
    REQUIRE(original.has<PrefabLinkComponent>());
    CHECK(original.get<PrefabLinkComponent>().path == kPath);

    auto made = SceneSerializer::instantiatePrefab(scene, v1, kPath);
    REQUIRE(made.size() == 1);
    Entity other = made.front();
    other.get<TransformComponent>().position = {10, 0, 0};     // posição da raiz: sempre da instância
    other.get<MeshRendererComponent>().color = {1, 0, 0, 1};    // alteração desta instância
    childNamed(scene, other, "Luz").get<PointLightComponent>().range = 3.0f;

    // Edita o original (a instância de onde o prefab saiu) e aplica ao prefab.
    original.get<MeshRendererComponent>().metallic = 0.9f;
    original.get<MeshRendererComponent>().color = {0, 0, 1, 1};
    childNamed(scene, original, "Luz").get<PointLightComponent>().intensity = 12.0f;
    SceneSerializer::recordPrefabOverrides(scene, other, v1);
    const std::string v2 = SceneSerializer::makePrefab(scene, original, kPath);
    CHECK(SceneSerializer::syncPrefab(scene, other, v2));

    const auto& mesh = other.get<MeshRendererComponent>();
    CHECK(mesh.metallic == doctest::Approx(0.9f));         // veio do prefab
    CHECK(mesh.color == glm::vec4(1, 0, 0, 1));            // ficou a da instância
    CHECK(other.get<TransformComponent>().position == glm::vec3(10, 0, 0));
    Entity light = childNamed(scene, other, "Luz");
    REQUIRE(light);
    CHECK(light.get<PointLightComponent>().intensity == doctest::Approx(12.0f));
    CHECK(light.get<PointLightComponent>().range == doctest::Approx(3.0f));

    // Sincronizar de novo com o mesmo prefab não muda nada.
    CHECK_FALSE(SceneSerializer::syncPrefab(scene, other, v2));
}

TEST_CASE("prefab ligado: componentes e filhos acrescentados ou apagados") {
    Scene scene;
    Entity original = buildLamp(scene);
    const std::string v1 = SceneSerializer::makePrefab(scene, original, kPath);
    Entity other = SceneSerializer::instantiatePrefab(scene, v1, kPath).front();

    // Na instância: acrescenta um som, tira o colisor e apaga a luz.
    other.add<AudioSourceComponent>();
    other.remove<BoxColliderComponent>();
    scene.destroyEntity(childNamed(scene, other, "Luz"));
    SceneSerializer::recordPrefabOverrides(scene, other, v1);

    // No prefab: um filho novo e o colisor mais largo.
    Entity flag = scene.createEntity("Bandeira");
    flag.add<MeshRendererComponent>();
    scene.setParent(flag, original, false);
    original.get<BoxColliderComponent>().size = {2, 2, 2};
    const std::string v2 = SceneSerializer::makePrefab(scene, original, kPath);
    SceneSerializer::syncPrefab(scene, other, v2);

    CHECK(other.has<AudioSourceComponent>());
    CHECK_FALSE(other.has<BoxColliderComponent>());
    CHECK_FALSE(childNamed(scene, other, "Luz")); // apagada de propósito: não volta
    Entity newFlag = childNamed(scene, other, "Bandeira");
    REQUIRE(newFlag);
    CHECK(newFlag.has<PrefabLinkComponent>());

    // Tirar a bandeira do prefab tira das instâncias.
    scene.destroyEntity(flag);
    const std::string v3 = SceneSerializer::makePrefab(scene, original, kPath);
    SceneSerializer::recordPrefabOverrides(scene, other, v2);
    SceneSerializer::syncPrefab(scene, other, v3);
    CHECK_FALSE(childNamed(scene, other, "Bandeira"));

    // Reverter traz tudo de volta como no prefab, menos a posição.
    other.get<TransformComponent>().position = {4, 0, 0};
    SceneSerializer::recordPrefabOverrides(scene, other, v3);
    SceneSerializer::revertPrefab(scene, other, v3);
    CHECK(other.has<BoxColliderComponent>());
    CHECK_FALSE(other.has<AudioSourceComponent>());
    CHECK(childNamed(scene, other, "Luz"));
    CHECK(other.get<TransformComponent>().position == glm::vec3(4, 0, 0));
}

TEST_CASE("prefab ligado: propriedades de script contam uma a uma") {
    Scene scene;
    Entity original = scene.createEntity("Inimigo");
    ScriptComponent script;
    script.path = "scripts/inimigo.lua";
    original.add<ScriptComponent>(script);
    const std::string v1 = SceneSerializer::makePrefab(scene, original, "prefabs/inimigo.izprefab");
    Entity other = SceneSerializer::instantiatePrefab(scene, v1, "prefabs/inimigo.izprefab").front();
    other.get<ScriptComponent>().properties["vidas"] = 5.0;
    SceneSerializer::recordPrefabOverrides(scene, other, v1);

    original.get<ScriptComponent>().properties["velocidade"] = 3.0;
    const std::string v2 = SceneSerializer::makePrefab(scene, original, "prefabs/inimigo.izprefab");
    SceneSerializer::syncPrefab(scene, other, v2);
    const auto& props = other.get<ScriptComponent>().properties;
    REQUIRE(props.contains("vidas"));
    REQUIRE(props.contains("velocidade"));
    CHECK(std::get<double>(props.at("vidas")) == doctest::Approx(5.0));
    CHECK(std::get<double>(props.at("velocidade")) == doctest::Approx(3.0));
}

TEST_CASE("prefab ligado: a ligação e as alterações são salvas com a cena") {
    Scene scene;
    Entity original = buildLamp(scene);
    const std::string v1 = SceneSerializer::makePrefab(scene, original, kPath);
    Entity other = SceneSerializer::instantiatePrefab(scene, v1, kPath).front();
    other.name() = "Poste da praça";
    other.get<MeshRendererComponent>().roughness = 0.1f;
    SceneSerializer::recordPrefabOverrides(scene, other, v1);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    CHECK(SceneSerializer::prefabInstances(loaded, kPath).size() == 2);
    Entity again = loaded.findByName("Poste da praça");
    REQUIRE(again);
    const auto& link = again.get<PrefabLinkComponent>();
    CHECK(link.path == kPath);
    CHECK(std::find(link.overrides.begin(), link.overrides.end(), "name") != link.overrides.end());
    CHECK(std::find(link.overrides.begin(), link.overrides.end(), "meshRenderer.roughness") != link.overrides.end());
    Entity light = childNamed(loaded, again, "Luz");
    REQUIRE(light);
    CHECK(SceneSerializer::prefabRoot(loaded, light) == again);

    // Ao abrir a cena, o prefab (que mudou enquanto estava fechada) é aplicado de novo.
    original.get<MeshRendererComponent>().roughness = 0.8f;
    original.get<MeshRendererComponent>().metallic = 0.7f;
    const std::string v2 = SceneSerializer::makePrefab(scene, original, kPath);
    SceneSerializer::syncPrefab(loaded, again, v2);
    CHECK(again.name() == "Poste da praça");
    CHECK(again.get<MeshRendererComponent>().roughness == doctest::Approx(0.1f));
    CHECK(again.get<MeshRendererComponent>().metallic == doctest::Approx(0.7f));

    SceneSerializer::unlinkPrefab(loaded, again);
    CHECK_FALSE(again.has<PrefabLinkComponent>());
    CHECK_FALSE(light.has<PrefabLinkComponent>());
}

TEST_CASE("prefab ligado: duplicar a instância continua ligado; prefab salvo não leva a ligação") {
    Scene scene;
    Entity original = buildLamp(scene);
    const std::string v1 = SceneSerializer::makePrefab(scene, original, kPath);
    CHECK(v1.find("\"prefab\"") == std::string::npos);
    Entity copy = scene.duplicateEntity(original);
    REQUIRE(copy.has<PrefabLinkComponent>());
    CHECK(copy.get<PrefabLinkComponent>().path == kPath);
    CHECK(SceneSerializer::prefabInstances(scene, kPath).size() == 2);
}

TEST_CASE("prefab ligado: o jogo sincroniza as cópias com os arquivos ao abrir a cena") {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "izi_prefab_disk_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "prefabs");

    Scene editorScene;
    Entity original = buildLamp(editorScene);
    const std::string v1 = SceneSerializer::makePrefab(editorScene, original, kPath);
    REQUIRE(SceneSerializer::saveText(v1, root / kPath));
    Entity copy = SceneSerializer::instantiatePrefab(editorScene, v1, kPath).front();
    copy.get<MeshRendererComponent>().color = {1, 0, 0, 1};
    SceneSerializer::recordPrefabOverrides(editorScene, copy, v1);
    const std::string savedScene = SceneSerializer::toString(editorScene);

    // O prefab muda depois que a cena foi salva (e a cena não é aberta no editor de novo).
    original.get<MeshRendererComponent>().metallic = 0.7f;
    REQUIRE(SceneSerializer::saveText(SceneSerializer::makePrefab(editorScene, original, kPath), root / kPath));

    Scene game;
    REQUIRE(SceneSerializer::fromString(game, savedScene));
    CHECK(SceneSerializer::syncPrefabsFromDisk(game, root) == 2);
    for (Entity instance : SceneSerializer::prefabInstances(game, kPath)) {
        CHECK(instance.get<MeshRendererComponent>().metallic == doctest::Approx(0.7f));
    }
    CHECK(game.findByName("Poste"));
    int red = 0;
    for (Entity instance : SceneSerializer::prefabInstances(game, kPath)) {
        red += instance.get<MeshRendererComponent>().color.r == 1.0f ? 1 : 0;
    }
    CHECK(red == 1); // a cor da cópia continua dela
    CHECK(SceneSerializer::syncPrefabsFromDisk(game, root) == 0);
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}

TEST_CASE("prefab ligado: sincronizar do disco com instância aninhada que some") {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "izi_prefab_nested_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "prefabs");

    Scene scene;
    Entity original = buildLamp(scene);
    const std::string v1 = SceneSerializer::makePrefab(scene, original, kPath);
    REQUIRE(SceneSerializer::saveText(v1, root / kPath));
    Entity box = scene.createEntity("Caixa");
    box.add<BoxColliderComponent>();
    const std::string boxPath = "prefabs/caixa.izprefab";
    const std::string boxText = SceneSerializer::makePrefab(scene, box, boxPath);
    REQUIRE(SceneSerializer::saveText(boxText, root / boxPath));

    Entity lamp = SceneSerializer::instantiatePrefab(scene, v1, kPath).front();
    Entity nested = SceneSerializer::instantiatePrefab(scene, boxText, boxPath).front();
    REQUIRE(scene.setParent(nested, childNamed(scene, lamp, "Luz"), false)); // caixa presa na Luz

    // O prefab do poste perde a Luz: a caixa presa nela vai junto.
    scene.destroyEntity(childNamed(scene, original, "Luz"));
    REQUIRE(SceneSerializer::saveText(SceneSerializer::makePrefab(scene, original, kPath), root / kPath));
    CHECK(SceneSerializer::syncPrefabsFromDisk(scene, root) >= 1);
    CHECK_FALSE(nested.valid());
    CHECK_FALSE(childNamed(scene, lamp, "Luz"));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}
