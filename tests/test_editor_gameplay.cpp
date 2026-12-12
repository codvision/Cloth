// Modelo das janelas de gameplay do editor (editor/src/gameplay/GameplayModel): o que as
// janelas listam, criam, editam, validam e simulam, sem janela nem GPU.
#include <doctest/doctest.h>

#include "gameplay/GameplayModel.h"

#include <izi/gameplay/GameWorld.h>
#include <izi/scene/SceneSerializer.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

using namespace izi;
using namespace izi::editor::gameplay;

namespace {

bool contains(const std::vector<std::string>& list, const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

std::vector<std::string> names(const std::vector<ActorRow>& rows) {
    std::vector<std::string> out;
    for (const ActorRow& row : rows) {
        out.push_back(row.name);
    }
    return out;
}

bool hasFix(const std::vector<Issue>& issues, Fix fix) {
    return std::any_of(issues.begin(), issues.end(), [&](const Issue& i) { return i.fix == fix; });
}

const Issue& issueWith(const std::vector<Issue>& issues, Fix fix) {
    const auto it = std::find_if(issues.begin(), issues.end(), [&](const Issue& i) { return i.fix == fix; });
    REQUIRE(it != issues.end());
    return *it;
}

Entity ground(Scene& scene) {
    Entity e = scene.createEntity("Chão");
    e.get<TransformComponent>().position = {0, 0, -0.5f};
    e.get<TransformComponent>().scale = {100, 100, 1};
    e.add<BoxColliderComponent>();
    return e;
}

} // namespace

TEST_CASE("Janelas de gameplay: registro com as seis janelas, títulos únicos") {
    std::set<std::string> titles;
    for (std::size_t i = 0; i < kWindowCount; ++i) {
        const WindowInfo& info = windows()[i];
        CHECK(static_cast<std::size_t>(info.id) == i);
        CHECK(&windowInfo(info.id) == &info);
        CHECK(std::string(info.menu).size() > 3);
        CHECK(std::string(info.tooltip).size() > 10);
        titles.insert(info.title);
    }
    CHECK(titles.size() == kWindowCount);
}

TEST_CASE("Criar pelos presets do menu produz Actors reais, com a janela certa") {
    Scene scene;
    for (const Preset preset : kPresets) {
        std::string error;
        const std::size_t before = scene.entityCount();
        Actor actor = createPreset(scene, preset, {1, 2, 0}, &error);
        REQUIRE_MESSAGE(actor.valid(), error);
        CHECK(actor.typeName() == presetType(preset));
        CHECK(actor.position() == glm::vec3(1, 2, 0));
        CHECK(scene.entityCount() > before);
        CHECK(bestWindowFor(scene, actor.handle()) == windowForPreset(preset));
    }
    const Entity player = scene.findByName("Personagem do jogador");
    REQUIRE(player);
    CHECK(categoryOf(scene, player.handle()) == Category::PlayerCharacter);
    CHECK(player.get<PawnComponent>().autoPossess == AutoPossess::Player);
    const auto children = scene.childrenOf(player.handle());
    REQUIRE(children.size() == 1); // corpo provisório
    CHECK(scene.wrap(children[0]).has<MeshRendererComponent>());
    CHECK(scene.findByName("Personagem com IA").get<PawnComponent>().autoPossess == AutoPossess::AI);

    // Nomes livres: o segundo vira "... 2".
    CHECK(createPreset(scene, Preset::PlayerStart, {}).name() == "Início do jogador 2");
    CHECK(uniqueName(scene, "Nada") == "Nada");

    // Tipo desconhecido: nada fica na cena.
    const std::size_t before = scene.entityCount();
    std::string error;
    CHECK_FALSE(createOfType(scene, "NaoExiste", {}, &error).valid());
    CHECK_FALSE(error.empty());
    CHECK(scene.entityCount() == before);
}

TEST_CASE("Actor Manager: lista, busca sem acento e filtro por tipo (com derivados)") {
    Scene scene;
    scene.createEntity("Entidade comum (não é Actor)");
    createPreset(scene, Preset::Actor, {});
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {});
    createPreset(scene, Preset::NpcCharacter, {});
    createPreset(scene, Preset::PlayerController, {});

    const auto all = listActors(scene);
    CHECK(all.size() == 4);
    CHECK_FALSE(contains(names(all), "Entidade comum (não é Actor)"));

    CHECK(names(listActors(scene, {.text = "INICIO"})).empty());
    CHECK(names(listActors(scene, {.text = "jogador"})).size() == 2); // personagem + controlador
    CHECK(names(listActors(scene, {.text = "Personagem com ia"})) == std::vector<std::string>{"Personagem com IA"});

    const auto characters = listActors(scene, {.type = "Character"});
    CHECK(characters.size() == 2); // Character e PlayerCharacter (derivado)
    CHECK(listActors(scene, {.type = "Character", .derived = false}).size() == 1);
    CHECK(listActors(scene, {.type = "Pawn"}).size() == 2);

    // Mudanças na cena aparecem na próxima listagem (sem ponteiros guardados).
    hero.setName("Herói");
    CHECK(contains(names(listActors(scene)), "Herói"));
    scene.destroyEntity(hero.entity());
    CHECK_FALSE(contains(names(listActors(scene)), "Herói"));
    CHECK_FALSE(hero.valid());
}

TEST_CASE("Actor Manager: estado na edição e durante o jogo") {
    Scene scene;
    ground(scene);
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {0, 0, 0.1f});
    Actor controller = createPreset(scene, Preset::PlayerController, {});
    controller.get<ControllerComponent>().pawn = hero.id();
    Actor npc = createPreset(scene, Preset::NpcCharacter, {3, 0, 0.1f});
    CHECK(actorStatus(scene, hero.handle()).find("jogador automático") != std::string::npos);
    CHECK(actorStatus(scene, hero.handle()).find("controlado por Controlador do jogador") != std::string::npos);
    CHECK(actorStatus(scene, controller.handle()).find("assume Personagem do jogador") != std::string::npos);
    CHECK(actorStatus(scene, npc.handle()) == "IA automática");

    scene.beginPlay();
    CHECK(actorStatus(scene, hero.handle()).find("possuído por Controlador do jogador") != std::string::npos);
    CHECK(actorStatus(scene, controller.handle()).find("possui Personagem do jogador") != std::string::npos);
    scene.endPlay();

    hero.get<ActorComponent>().type = "TipoApagado";
    CHECK(actorStatus(scene, hero.handle()).find("tipo não registrado") != std::string::npos);
    CHECK_FALSE(listActors(scene, {.type = "TipoApagado"}).front().registered);
}

TEST_CASE("Padrões do tipo: componentes exigidos e o que a instância mudou") {
    Scene scene;
    TypeDefaults defaults;
    const auto required = defaults.requiredComponents(scene.actorTypes(), "PlayerCharacter");
    for (const char* key : {"transform", "capsuleCollider", "characterController", "actor", "pawn", "layer"}) {
        CHECK_MESSAGE(contains(required, key), key);
    }
    CHECK_FALSE(contains(required, "script"));
    CHECK(defaults.requiredComponents(scene.actorTypes(), "NaoExiste").empty());

    Actor hero = createPreset(scene, Preset::PlayerCharacter, {5, 0, 0});
    CHECK(changedFromType(scene, hero.entity(), defaults).empty()); // posição e nome não contam

    hero.get<CharacterControllerComponent>().runSpeed = 7.5f;
    hero.add<ScriptComponent>();
    hero.remove<LayerComponent>();
    const auto changes = changedFromType(scene, hero.entity(), defaults);
    CHECK(contains(changes, "characterController.runSpeed"));
    CHECK(contains(changes, "+script"));
    CHECK(contains(changes, "-layer"));
    CHECK(changes.size() == 3);

    const auto reference = defaults.component<CharacterControllerComponent>(scene.actorTypes(), "PlayerCharacter");
    REQUIRE(reference);
    CHECK_FALSE(reference->playerControlled);
    const auto movement = changedMovementFields(hero.get<CharacterControllerComponent>(), *reference);
    REQUIRE(movement.size() == 1);
    CHECK(std::string(movement[0]->key) == "runSpeed");
    // "Restaurar padrão" usa o mesmo membro.
    hero.get<CharacterControllerComponent>().*(movement[0]->member) = (*reference).*(movement[0]->member);
    CHECK(changedMovementFields(hero.get<CharacterControllerComponent>(), *reference).empty());

    // Sem ActorComponent (entidade comum) não há tipo para comparar.
    CHECK(changedFromType(scene, scene.createEntity("X"), defaults).empty());
}

TEST_CASE("Campos de movimento cobrem o componente real e têm limites válidos") {
    std::set<std::string> keys;
    for (const FloatField& field : movementFields()) {
        CHECK(field.min < field.max);
        CHECK(field.speed > 0.0f);
        CharacterControllerComponent c;
        const float value = c.*field.member;
        CHECK_MESSAGE((value >= field.min && value <= field.max), field.key);
        keys.insert(field.key);
    }
    CHECK(keys.size() == movementFields().size());
    for (const char* key : {"runSpeed", "sprintSpeed", "groundAcceleration", "groundDeceleration", "airAcceleration",
                            "jumpSpeed", "gravity", "maxSlope", "stepHeight"}) {
        CHECK_MESSAGE(keys.contains(key), key);
    }
}

TEST_CASE("Composição: árvore com filhos, exigidos, adicionar e remover por chave") {
    Scene scene;
    TypeDefaults defaults;
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {});
    const ComponentNode tree = componentTree(scene, hero.entity(), defaults);
    CHECK(tree.name == "Personagem do jogador");
    REQUIRE(tree.children.size() == 1);
    CHECK(tree.children[0].name == "Corpo");
    const auto required = [&](const ComponentNode& node, const std::string& key) {
        for (const ComponentInfo& c : node.components) {
            if (c.key == key) {
                return c.required;
            }
        }
        FAIL("componente ausente: " << key);
        return false;
    };
    CHECK(required(tree, "characterController"));
    CHECK(required(tree, "transform"));
    CHECK_FALSE(required(tree.children[0], "meshRenderer")); // o corpo é livre

    Entity e = hero.entity();
    CHECK_FALSE(hasComponent(e, "characterAudio"));
    CHECK(addComponent(e, "characterAudio"));
    CHECK(e.has<CharacterAudioComponent>());
    CHECK_FALSE(addComponent(e, "characterAudio")); // já tem
    CHECK_FALSE(addComponent(e, "naoExiste"));
    CHECK(removeComponent(e, "characterAudio"));
    CHECK_FALSE(removeComponent(e, "characterAudio"));
    CHECK_FALSE(removeComponent(e, "transform")); // nunca
    CHECK(allComponents().size() > 20);
}

TEST_CASE("Eventos: só os que o runtime chama para esta entidade, e o que o script implementa") {
    Scene scene;
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {});
    const std::string script = R"(
local Heroi = {}
function Heroi:start() end
function Heroi:onPossessed(c) end
Heroi.onTouch = function(self, outro) end
return Heroi
)";
    const auto events = availableEvents(scene, hero.entity(), script);
    const auto find = [&](const std::string& name) -> const EventInfo* {
        for (const EventInfo& e : events) {
            if (e.name == name && e.lua) {
                return &e;
            }
        }
        return nullptr;
    };
    REQUIRE(find("onPossessed"));
    CHECK(find("onPossessed")->implemented);
    CHECK(find("start")->implemented);
    CHECK(find("onTouch")->implemented);
    CHECK_FALSE(find("update")->implemented);
    CHECK(find("onTriggerEnter"));
    CHECK_FALSE(find("onEnter"));     // não é gatilho
    CHECK_FALSE(find("onPossess"));   // não é controlador
    CHECK_FALSE(find("onJointBreak")); // não tem junta
    CHECK(std::none_of(events.begin(), events.end(), [](const EventInfo& e) { return !e.lua; })); // sem comportamento C++

    Actor controller = createPreset(scene, Preset::AIController, {});
    const auto controllerEvents = availableEvents(scene, controller.entity(), "");
    CHECK(std::any_of(controllerEvents.begin(), controllerEvents.end(), [](const EventInfo& e) { return e.name == "onPossess"; }));

    // Tipo com comportamento C++: os callbacks do ActorBehavior aparecem.
    ActorType type;
    type.name = "Porta";
    type.parent = "Actor";
    type.behavior = [] { return std::make_unique<ActorBehavior>(); };
    REQUIRE(scene.actorTypes().add(type));
    Actor door = createOfType(scene, "Porta", {});
    const auto doorEvents = availableEvents(scene, door.entity(), "");
    CHECK(std::any_of(doorEvents.begin(), doorEvents.end(), [](const EventInfo& e) { return !e.lua && e.name == "beginPlay"; }));

    CHECK(scriptDefines("function M.update(dt) end", "update"));
    CHECK_FALSE(scriptDefines("-- function M:update() (comentário sem definição útil)", "updated"));
    CHECK_FALSE(scriptDefines("", "update"));
}

TEST_CASE("Partes do personagem: malha no filho, sons, câmeras que o seguem") {
    Scene scene;
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {});
    Entity camera = scene.createEntity("Câmera");
    camera.add<CameraComponent>().target = hero.id();
    Entity other = scene.createEntity("Outra câmera");
    other.add<CameraComponent>().primary = false;
    CharacterParts parts = characterParts(scene, hero.entity());
    REQUIRE(parts.mesh);
    CHECK(parts.mesh.name() == "Corpo");
    CHECK_FALSE(parts.animator);
    CHECK_FALSE(parts.audio);
    REQUIRE(parts.cameras.size() == 1);
    CHECK(parts.cameras[0] == camera);
    CHECK(primaryCamera(scene) == camera);

    hero.add<CharacterAudioComponent>();
    parts.mesh.add<AnimatorComponent>();
    parts = characterParts(scene, hero.entity());
    CHECK(parts.audio == hero.entity());
    CHECK(parts.animator.name() == "Corpo");
    CHECK(characterParts(scene, Entity{}).cameras.empty()); // sem crash com entidade vazia
}

TEST_CASE("Controllers: lista, Pawns aceitos, controlador colocado e 'tornar jogador'") {
    Scene scene;
    Actor a = createPreset(scene, Preset::PlayerCharacter, {});
    Actor b = createPreset(scene, Preset::Character, {});
    b.get<PawnComponent>().accept = PawnControllers::AI;
    Actor c = createPreset(scene, Preset::Character, {});
    c.get<PawnComponent>().accept = PawnControllers::Player;
    Actor pc = createPreset(scene, Preset::PlayerController, {});
    createPreset(scene, Preset::AIController, {});

    const auto rows = listControllers(scene);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].kind == ControllerKind::Player);
    CHECK(rows[1].kind == ControllerKind::AI);
    CHECK(rows[0].configuredPawn.isNull());

    const auto forPlayer = possessablePawns(scene, ControllerKind::Player);
    const auto forAI = possessablePawns(scene, ControllerKind::AI);
    CHECK(forPlayer.size() == 2); // a e c
    CHECK(forAI.size() == 2);     // a e b
    CHECK(std::find(forPlayer.begin(), forPlayer.end(), b.id()) == forPlayer.end());

    CHECK_FALSE(placedControllerFor(scene, a.id()));
    const auto changes = makeScenePlayer(scene, c.entity());
    CHECK_FALSE(changes.empty());
    CHECK(c.get<PawnComponent>().autoPossess == AutoPossess::Player);
    CHECK(a.get<PawnComponent>().autoPossess == AutoPossess::Disabled);
    CHECK(pc.get<ControllerComponent>().pawn == c.id());
    CHECK(placedControllerFor(scene, c.id()) == pc.entity());
    CHECK(makeScenePlayer(scene, c.entity()).empty()); // já é
    CHECK(makeScenePlayer(scene, scene.createEntity("Não é Pawn")).empty());

    // No jogo, o controlador possui de verdade quem foi configurado.
    scene.beginPlay();
    CHECK(listControllers(scene)[0].runtimePawn == c.id());
    scene.endPlay();
}

TEST_CASE("Inícios do jogador: o escolhido segue a regra do GameMode (ativo e marca)") {
    Scene scene;
    Actor a = createPreset(scene, Preset::PlayerStart, {1, 0, 0});
    Actor b = createPreset(scene, Preset::PlayerStart, {2, 0, 0});
    b.get<PlayerStartComponent>().tag = "porta";
    auto starts = listPlayerStarts(scene);
    REQUIRE(starts.size() == 2);
    CHECK(starts[0].chosen);
    CHECK_FALSE(starts[1].chosen);
    a.get<PlayerStartComponent>().enabled = false;
    starts = listPlayerStarts(scene);
    CHECK(starts[1].chosen);
    a.get<PlayerStartComponent>().enabled = true;
    scene.gameMode().startTag = "porta";
    starts = listPlayerStarts(scene);
    CHECK_FALSE(starts[0].chosen);
    CHECK(starts[1].chosen);
    CHECK(starts[1].position.x == doctest::Approx(2.0f));
}

TEST_CASE("Verificação do GameMode: problemas reais e correções que mudam a cena") {
    Scene scene;
    SUBCASE("cena vazia: falta jogador; a correção cria um Início") {
        const auto issues = validateGameMode(scene);
        const Issue& issue = issueWith(issues, Fix::CreatePlayerStart);
        CHECK(issue.severity == Severity::Warning);
        CHECK(applyFix(scene, issue, {4, 0, 0}));
        REQUIRE(listPlayerStarts(scene).size() == 1);
        CHECK(listPlayerStarts(scene)[0].position.x == doctest::Approx(4.0f));
        CHECK_FALSE(hasFix(validateGameMode(scene), Fix::CreatePlayerStart));
    }
    SUBCASE("tipos inválidos e prefab ausente") {
        scene.gameMode().defaultPawn = "PlayerStart"; // não é Pawn
        scene.gameMode().playerController = "AIController";
        auto issues = validateGameMode(scene);
        CHECK(issueWith(issues, Fix::UseBuiltinPawn).severity == Severity::Error);
        CHECK(applyFix(scene, issueWith(issues, Fix::UseBuiltinPawn), {}));
        CHECK(applyFix(scene, issueWith(issues, Fix::UseBuiltinController), {}));
        CHECK(scene.gameMode().defaultPawn == "PlayerCharacter");
        CHECK(scene.gameMode().playerController == "PlayerController");

        scene.gameMode().defaultPawnPrefab = "prefabs/sumiu.izprefab";
        issues = validateGameMode(scene, [](const std::string&) { return false; });
        CHECK(applyFix(scene, issueWith(issues, Fix::ClearPrefab), {}));
        CHECK(scene.gameMode().defaultPawnPrefab.empty());
        CHECK_FALSE(hasFix(validateGameMode(scene, [](const std::string&) { return true; }), Fix::ClearPrefab));
    }
    SUBCASE("marca sem Início e Inícios desligados") {
        Actor start = createPreset(scene, Preset::PlayerStart, {});
        scene.gameMode().startTag = "fase2";
        CHECK(applyFix(scene, issueWith(validateGameMode(scene), Fix::ClearStartTag), {}));
        CHECK(scene.gameMode().startTag.empty());
        start.get<PlayerStartComponent>().enabled = false;
        CHECK(applyFix(scene, issueWith(validateGameMode(scene), Fix::EnableStarts), {}));
        CHECK(start.get<PlayerStartComponent>().enabled);
    }
    SUBCASE("dois jogadores automáticos e personagem antigo") {
        Actor first = createPreset(scene, Preset::PlayerCharacter, {});
        Actor second = createPreset(scene, Preset::PlayerCharacter, {});
        Entity legacy = scene.createEntity("Antigo");
        legacy.add<CharacterControllerComponent>(); // playerControlled = true
        auto issues = validateGameMode(scene);
        CHECK(applyFix(scene, issueWith(issues, Fix::KeepFirstPlayer), {}));
        CHECK(first.get<PawnComponent>().autoPossess == AutoPossess::Player);
        CHECK(second.get<PawnComponent>().autoPossess == AutoPossess::Disabled);
        issues = validateGameMode(scene);
        const Issue& convert = issueWith(issues, Fix::ConvertLegacyPlayer);
        CHECK(convert.severity == Severity::Warning); // conflito com o Pawn do jogador
        CHECK(applyFix(scene, convert, {}));
        CHECK(legacy.has<PawnComponent>());
        CHECK(legacy.get<ActorComponent>().type == "PlayerCharacter");
        CHECK(legacy.get<PawnComponent>().autoPossess == AutoPossess::Player);
        CHECK(first.get<PawnComponent>().autoPossess == AutoPossess::Disabled);
        CHECK_FALSE(hasFix(validateGameMode(scene), Fix::ConvertLegacyPlayer));
    }
    SUBCASE("controlador apontando para um Pawn apagado") {
        Actor hero = createPreset(scene, Preset::PlayerCharacter, {});
        Actor pc = createPreset(scene, Preset::PlayerController, {});
        pc.get<ControllerComponent>().pawn = hero.id();
        scene.destroyEntity(hero.entity());
        const auto issues = validateGameMode(scene);
        const Issue& issue = issueWith(issues, Fix::ClearControllerPawn);
        CHECK(issue.entity == pc.id());
        CHECK(applyFix(scene, issue, {}));
        CHECK(pc.get<ControllerComponent>().pawn.isNull());
    }
}

TEST_CASE("Simular o início roda o GameMode real numa cópia, sem mexer na cena") {
    Scene scene;
    ground(scene);
    createPreset(scene, Preset::PlayerStart, {6, -1, 0.1f}).setRotation({0, 0, 90});
    const std::string before = SceneSerializer::toString(scene);
    const std::size_t count = scene.entityCount();

    StartPreview preview = previewGameStart(scene);
    REQUIRE(preview.ok);
    CHECK(preview.pawnCreated);
    CHECK(preview.controllerCreated);
    CHECK(preview.pawnType == "PlayerCharacter");
    CHECK(preview.position.x == doctest::Approx(6.0f));
    CHECK(preview.yaw == doctest::Approx(90.0f));
    CHECK_FALSE(preview.start.isNull());
    CHECK(preview.entitiesCreated == 2);
    CHECK(scene.entityCount() == count);
    CHECK(scene.world() == nullptr);
    CHECK(SceneSerializer::toString(scene) == before);

    // Com um jogador colocado, ele é usado (nada novo além do controlador).
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {-3, 0, 0.1f});
    preview = previewGameStart(scene);
    CHECK(preview.pawn == hero.id());
    CHECK_FALSE(preview.pawnCreated);
    CHECK(preview.start.isNull());

    // Desligado: ninguém.
    scene.gameMode().policy = PlayerSpawnPolicy::Disabled;
    hero.get<PawnComponent>().autoPossess = AutoPossess::Disabled;
    preview = previewGameStart(scene);
    CHECK(preview.ok);
    CHECK(preview.pawn.isNull());
}

TEST_CASE("Edições das janelas persistem ao salvar e reabrir a cena") {
    Scene scene;
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {});
    Actor npc = createPreset(scene, Preset::Character, {});
    Actor pc = createPreset(scene, Preset::PlayerController, {});
    makeScenePlayer(scene, npc.entity());
    npc.get<CharacterControllerComponent>().sprintSpeed = 12.0f;
    Entity e = npc.entity();
    addComponent(e, "characterAudio");
    pc.get<ControllerComponent>().actions.sprint = "turbo";
    scene.gameMode().policy = PlayerSpawnPolicy::AtPlayerStart;

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    const Entity npc2 = loaded.findById(npc.id());
    REQUIRE(npc2);
    CHECK(npc2.get<PawnComponent>().autoPossess == AutoPossess::Player);
    CHECK(npc2.get<CharacterControllerComponent>().sprintSpeed == doctest::Approx(12.0f));
    CHECK(npc2.has<CharacterAudioComponent>());
    CHECK(loaded.findById(hero.id()).get<PawnComponent>().autoPossess == AutoPossess::Disabled);
    CHECK(loaded.findById(pc.id()).get<ControllerComponent>().pawn == npc.id());
    CHECK(loaded.findById(pc.id()).get<ControllerComponent>().actions.sprint == "turbo");
    CHECK(loaded.gameMode().policy == PlayerSpawnPolicy::AtPlayerStart);
    TypeDefaults defaults;
    CHECK(contains(changedFromType(loaded, npc2, defaults), "characterController.sprintSpeed"));
}

TEST_CASE("Fechar a cena e abrir outra: nada da anterior continua válido") {
    Scene scene;
    TypeDefaults defaults;
    Actor hero = createPreset(scene, Preset::PlayerCharacter, {});
    const auto rows = listActors(scene);
    REQUIRE(rows.size() == 1);
    const UUID id = rows[0].id;

    Scene other;
    createPreset(other, Preset::Actor, {});
    REQUIRE(SceneSerializer::fromString(scene, SceneSerializer::toString(other)));
    CHECK_FALSE(hero.valid());
    CHECK_FALSE(scene.findById(id));
    const bool stale = scene.registry().valid(rows[0].handle) && scene.registry().all_of<PawnComponent>(rows[0].handle);
    CHECK_FALSE(stale);
    CHECK(listActors(scene).size() == 1);
    CHECK(listActors(scene)[0].type == "Actor");
    // O cache de padrões continua servindo depois da troca.
    CHECK(changedFromType(scene, scene.findById(listActors(scene)[0].id), defaults).empty());
    scene.clear();
    CHECK(listActors(scene).empty());
    CHECK(componentTree(scene, Entity{}, defaults).components.empty());
    CHECK(availableEvents(scene, Entity{}, "").empty());
}
