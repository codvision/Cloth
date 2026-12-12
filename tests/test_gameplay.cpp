// Gameplay framework: Actor (handle sobre a entidade EnTT), ciclo de vida, Pawn,
// Controllers, Character, GameMode/PlayerStart, persistência e API Lua.
#include <doctest/doctest.h>

#include <izi/gameplay/Actor.h>
#include <izi/gameplay/ActorTypes.h>
#include <izi/gameplay/GameWorld.h>
#include <izi/scene/AssetReferences.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/script/ScriptRuntime.h>

#include <nlohmann/json.hpp>

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace izi;

namespace {

constexpr float kDt = 1.0f / 60.0f;

void run(Scene& scene, int frames, const PlayerInput& input = {}) {
    for (int i = 0; i < frames; ++i) {
        scene.update(kDt, input);
        scene.fixedUpdate(kDt);
        scene.lateUpdate(kDt, 1.0f);
    }
}

Entity box(Scene& scene, const char* name, glm::vec3 center, glm::vec3 size, glm::vec3 rotation = {}) {
    Entity e = scene.createEntity(name);
    auto& t = e.get<TransformComponent>();
    t.position = center;
    t.scale = size;
    t.rotation = rotation;
    e.add<BoxColliderComponent>();
    return e;
}

Entity ground(Scene& scene) {
    return box(scene, "Chão", {0, 0, -0.5f}, {200, 200, 1});
}

std::size_t countType(Scene& scene, const char* type) {
    std::size_t count = 0;
    for (auto [e, actor] : scene.registry().view<ActorComponent>().each()) {
        count += actor.type == type ? 1 : 0;
    }
    return count;
}

// Arquivos "em memória" para scripts e prefabs.
struct FakeProject {
    std::map<std::string, std::string> files;
    std::map<std::string, std::uint64_t> versions;

    void write(const std::string& path, std::string text) {
        files[path] = std::move(text);
        ++versions[path];
    }

    ScriptLoader loader() {
        ScriptLoader l;
        l.load = [this](const std::string& path) -> std::optional<std::string> {
            const auto it = files.find(path);
            return it == files.end() ? std::nullopt : std::optional(it->second);
        };
        l.version = [this](const std::string& path) { return versions[path]; };
        return l;
    }
};

// Comportamento que anota cada callback ("A:beginPlay"...) numa lista compartilhada.
struct Recorder : ActorBehavior {
    std::shared_ptr<std::vector<std::string>> log;
    explicit Recorder(std::shared_ptr<std::vector<std::string>> l) : log(std::move(l)) {}

    void note(const Actor& self, const char* what) { log->push_back(self.name() + ":" + what); }
    void onSpawn(const Actor& self) override { note(self, "onSpawn"); }
    void beginPlay(const Actor& self) override { note(self, "beginPlay"); }
    void tick(const Actor& self, float) override { note(self, "tick"); }
    void fixedTick(const Actor& self, float) override { note(self, "fixedTick"); }
    void lateTick(const Actor& self, float) override { note(self, "lateTick"); }
    void endPlay(const Actor& self, EndPlayReason reason) override {
        note(self, reason == EndPlayReason::Destroyed ? "endPlay(destroyed)" : "endPlay(end)");
    }
    void onPossessed(const Actor& self, const Actor& c) override { log->push_back(self.name() + ":possessedBy:" + c.name()); }
    void onUnpossessed(const Actor& self, const Actor& c) override {
        log->push_back(self.name() + ":unpossessedBy:" + c.name());
    }
};

// Registra "Gravador" (Actor) com o Recorder; devolve o log.
std::shared_ptr<std::vector<std::string>> registerRecorder(Scene& scene, const char* name = "Gravador",
                                                           const char* parent = "Actor") {
    auto log = std::make_shared<std::vector<std::string>>();
    ActorType type;
    type.name = name;
    type.parent = parent;
    type.behavior = [log] { return std::make_unique<Recorder>(log); };
    REQUIRE(scene.actorTypes().add(std::move(type)));
    return log;
}

ScriptComponent script(const char* path) {
    ScriptComponent component;
    component.path = path;
    return component;
}

std::size_t countOf(const std::vector<std::string>& log, const std::string& entry) {
    return static_cast<std::size_t>(std::count(log.begin(), log.end(), entry));
}

std::ptrdiff_t indexOf(const std::vector<std::string>& log, const std::string& entry) {
    const auto it = std::find(log.begin(), log.end(), entry);
    return it == log.end() ? -1 : it - log.begin();
}

} // namespace

// ===========================================================================
// Actor
// ===========================================================================

TEST_CASE("Actor: handle válido, transform, componentes e nome") {
    Scene scene;
    const std::size_t before = scene.entityCount();
    std::string error;
    Actor crate = createActor(scene, "Actor", {.name = "Caixa", .position = {1, 2, 3}}, &error);
    REQUIRE(crate.valid());
    CHECK(error.empty());
    CHECK(scene.entityCount() == before + 1);
    CHECK(crate.name() == "Caixa");
    CHECK(crate.typeName() == "Actor");
    CHECK(crate.isA("Actor"));
    CHECK_FALSE(crate.isA("Pawn"));
    CHECK(crate.position() == glm::vec3(1, 2, 3));
    CHECK(crate.scene() == &scene);
    CHECK(crate.world() == nullptr); // fora do jogo

    crate.setPosition({4, 5, 6});
    crate.setRotation({0, 0, 90});
    crate.setScale({2, 2, 2});
    CHECK(crate.entity().get<TransformComponent>().position == glm::vec3(4, 5, 6));
    CHECK(crate.rotation().z == doctest::Approx(90.0f));
    CHECK(crate.scale() == glm::vec3(2));
    crate.setName("Caixote");
    CHECK(crate.entity().get<NameComponent>().name == "Caixote");

    // Componentes ECS: o Actor é a própria entidade (nada duplicado).
    CHECK_FALSE(crate.has<BoxColliderComponent>());
    crate.add<BoxColliderComponent>();
    CHECK(crate.has<BoxColliderComponent>());
    CHECK(scene.registry().all_of<BoxColliderComponent>(crate.handle()));
    CHECK(crate.tryGet<SphereColliderComponent>() == nullptr);
    CHECK(crate.remove<BoxColliderComponent>());
    CHECK_FALSE(crate.has<BoxColliderComponent>());

    // O mesmo Actor por handle, UUID ou Entity.
    CHECK(Actor::of(scene, crate.id()) == crate);
    CHECK(Actor::of(scene, crate.handle()) == crate);
    CHECK(Actor::of(scene, crate.entity()) == crate);
}

TEST_CASE("Actor: hierarquia pai/filho") {
    Scene scene;
    Actor parent = createActor(scene, "Actor", {.name = "Pai", .position = {10, 0, 0}});
    Actor child = createActor(scene, "Actor", {.name = "Filho", .position = {1, 0, 0}, .parent = parent.id()});
    REQUIRE(child.valid());
    CHECK(child.parent() == parent);
    REQUIRE(parent.children().size() == 1);
    CHECK(parent.children()[0] == child);
    CHECK(child.worldPosition().x == doctest::Approx(11.0f));

    CHECK(child.detach());
    CHECK_FALSE(child.parent().valid());
    CHECK(child.worldPosition().x == doctest::Approx(11.0f)); // manteve a posição no mundo
    CHECK(child.attachTo(parent, false));
    CHECK(child.position().x == doctest::Approx(11.0f));
    CHECK(child.worldPosition().x == doctest::Approx(21.0f));
    CHECK_FALSE(parent.attachTo(child)); // ciclo
}

TEST_CASE("Actor: destruir invalida o handle (mesmo se a entidade for reaproveitada)") {
    Scene scene;
    Actor a = createActor(scene, "Actor", {.name = "A"});
    Actor child = createActor(scene, "Actor", {.name = "B", .parent = a.id()});
    const UUID id = a.id();
    const entt::entity handle = a.handle();
    scene.destroyEntity(a.entity());
    CHECK_FALSE(a.valid());
    CHECK_FALSE(child.valid()); // filhos vão junto
    CHECK(a.id() == id);        // ainda legível para mensagens
    CHECK(a.handle() == entt::entity{entt::null});
    CHECK_FALSE(a.entity());
    CHECK(a.name().empty());
    CHECK(a.transform() == nullptr);
    a.setPosition({1, 1, 1}); // não faz nada (nem quebra)

    // A próxima entidade pode reusar o índice do EnTT: o handle antigo não a enxerga.
    Entity reused = scene.createEntity("Outra");
    (void)reused;
    (void)handle;
    CHECK_FALSE(a.valid());
    CHECK_FALSE(Actor::of(scene, id).valid());
}

TEST_CASE("Actor: limpar, recarregar ou destruir a cena invalida os handles") {
    SUBCASE("clear") {
        Scene scene;
        Actor a = createActor(scene, "Actor", {.name = "A"});
        scene.clear();
        CHECK_FALSE(a.valid());
        CHECK(a.scene() == nullptr);
    }
    SUBCASE("carregar outra cena por cima (mesmos UUIDs)") {
        Scene scene;
        Actor a = createActor(scene, "Actor", {.name = "A"});
        const std::string text = SceneSerializer::toString(scene);
        REQUIRE(SceneSerializer::fromString(scene, text));
        CHECK_FALSE(a.valid()); // a cena é outra, ainda que o UUID exista nela
        CHECK(Actor::of(scene, a.id()).valid());
    }
    SUBCASE("a cena foi destruída") {
        auto scene = std::make_unique<Scene>();
        Actor a = createActor(*scene, "Actor", {.name = "A"});
        scene.reset();
        CHECK_FALSE(a.valid());
        CHECK(a.scene() == nullptr);
        CHECK(a.name().empty());
    }
}

// ===========================================================================
// Ciclo de vida e spawn
// ===========================================================================

TEST_CASE("Ciclo de vida: onSpawn de todos antes do beginPlay, ticks e endPlay, sem duplicar") {
    Scene scene;
    auto log = registerRecorder(scene);
    createActor(scene, "Gravador", {.name = "A"});
    createActor(scene, "Gravador", {.name = "B"});

    scene.beginPlay();
    REQUIRE(scene.world());
    std::vector<std::string> expected{"A:onSpawn", "B:onSpawn", "A:beginPlay", "B:beginPlay"};
    CHECK(*log == expected);

    log->clear();
    run(scene, 1);
    expected = {"A:tick", "B:tick", "A:fixedTick", "B:fixedTick", "A:lateTick", "B:lateTick"};
    CHECK(*log == expected);

    log->clear();
    scene.endPlay();
    expected = {"A:endPlay(end)", "B:endPlay(end)"};
    CHECK(*log == expected);
    CHECK(scene.world() == nullptr);
}

TEST_CASE("Ciclo de vida: flags de tick desligam etapas") {
    Scene scene;
    auto log = registerRecorder(scene);
    Actor a = createActor(scene, "Gravador", {.name = "A"});
    a.get<ActorComponent>().tick = false;
    a.get<ActorComponent>().lateTick = false;
    scene.beginPlay();
    log->clear();
    run(scene, 2);
    CHECK(countOf(*log, "A:tick") == 0);
    CHECK(countOf(*log, "A:lateTick") == 0);
    CHECK(countOf(*log, "A:fixedTick") == 2);
}

namespace {

// Cria um "Filho" no primeiro tick; destrói a si mesmo ou outro quando pedido.
struct Spawner : Recorder {
    using Recorder::Recorder;
    bool spawned = false;
    void tick(const Actor& self, float dt) override {
        Recorder::tick(self, dt);
        if (!spawned) {
            spawned = true;
            self.world()->spawn("Gravador", {.name = "Filho"});
        }
    }
};

struct Killer : Recorder {
    using Recorder::Recorder;
    std::string victim; // vazio = a si mesmo
    void tick(const Actor& self, float dt) override {
        Recorder::tick(self, dt);
        if (victim.empty()) {
            self.world()->destroy(self);
        } else {
            const Entity target = self.scene()->findByName(victim);
            self.world()->destroy(Actor::of(*self.scene(), target));
        }
    }
};

} // namespace

TEST_CASE("Spawn durante o tick: entra na hora, sem invalidar a iteração") {
    Scene scene;
    auto log = registerRecorder(scene);
    ActorType spawner;
    spawner.name = "Spawner";
    spawner.parent = "Actor";
    spawner.behavior = [log] { return std::make_unique<Spawner>(log); };
    REQUIRE(scene.actorTypes().add(std::move(spawner)));
    createActor(scene, "Spawner", {.name = "S"});
    createActor(scene, "Gravador", {.name = "B"});
    scene.beginPlay();
    log->clear();

    run(scene, 1);
    // O filho nasce dentro do tick de S: onSpawn + beginPlay na hora, mas só recebe tick no
    // próximo quadro (a etapa em curso itera uma cópia da lista).
    CHECK(indexOf(*log, "Filho:onSpawn") > indexOf(*log, "S:tick"));
    CHECK(indexOf(*log, "Filho:beginPlay") == indexOf(*log, "Filho:onSpawn") + 1);
    CHECK(countOf(*log, "Filho:tick") == 0);
    CHECK(countOf(*log, "B:tick") == 1);
    CHECK(countOf(*log, "Filho:fixedTick") == 1); // próxima etapa já o inclui

    run(scene, 1);
    CHECK(countOf(*log, "Filho:tick") == 1);
    CHECK(countOf(*log, "Filho:onSpawn") == 1);
    CHECK(countOf(*log, "Filho:beginPlay") == 1);
    CHECK(scene.findByName("Filho"));
    CHECK(countType(scene, "Gravador") == 2); // B + Filho (o Spawner só cria uma vez)
}

TEST_CASE("Destruir durante o tick: pendente até o fim da etapa, determinístico") {
    SUBCASE("a si mesmo") {
        Scene scene;
        auto log = registerRecorder(scene);
        ActorType killer;
        killer.name = "Killer";
        killer.parent = "Actor";
        killer.behavior = [log] { return std::make_unique<Killer>(log); };
        REQUIRE(scene.actorTypes().add(std::move(killer)));
        Actor k = createActor(scene, "Killer", {.name = "K"});
        createActor(scene, "Gravador", {.name = "B"});
        scene.beginPlay();
        log->clear();
        scene.update(kDt, {});
        // Destruído depois da etapa: B ainda recebeu o tick; K não recebe mais nada.
        const std::vector<std::string> expected{"K:tick", "B:tick", "K:endPlay(destroyed)"};
        CHECK(*log == expected);
        CHECK_FALSE(k.valid());
        scene.fixedUpdate(kDt);
        scene.lateUpdate(kDt, 1.0f);
        CHECK(countOf(*log, "K:fixedTick") == 0);
        CHECK(scene.world()->behaviorCount() == 1);
    }
    SUBCASE("outro que vem depois na ordem não recebe o tick") {
        Scene scene;
        auto log = registerRecorder(scene);
        ActorType killer;
        killer.name = "Killer";
        killer.parent = "Actor";
        killer.behavior = [log] {
            auto k = std::make_unique<Killer>(log);
            k->victim = "B";
            return k;
        };
        REQUIRE(scene.actorTypes().add(std::move(killer)));
        createActor(scene, "Killer", {.name = "K"});
        Actor b = createActor(scene, "Gravador", {.name = "B"});
        scene.beginPlay();
        log->clear();
        scene.update(kDt, {});
        CHECK(b.pendingDestroy() == false); // já foi: handle inválido
        CHECK_FALSE(b.valid());
        CHECK(countOf(*log, "B:tick") == 0);
        CHECK(countOf(*log, "B:endPlay(destroyed)") == 1);
        CHECK(countOf(*log, "K:endPlay(destroyed)") == 0);
    }
    SUBCASE("fora de etapas é imediato") {
        Scene scene;
        auto log = registerRecorder(scene);
        Actor a = createActor(scene, "Gravador", {.name = "A"});
        scene.beginPlay();
        scene.world()->destroy(a);
        CHECK_FALSE(a.valid());
        CHECK(log->back() == "A:endPlay(destroyed)");
        scene.endPlay();
        CHECK(countOf(*log, "A:endPlay(end)") == 0); // endPlay só uma vez
    }
}

TEST_CASE("Spawn que falha não deixa entidade parcial") {
    Scene scene;
    const std::size_t before = scene.entityCount();
    std::string error;

    Actor unknown = createActor(scene, "NaoExiste", {}, &error);
    CHECK_FALSE(unknown.valid());
    CHECK_FALSE(error.empty());
    CHECK(scene.entityCount() == before);

    ActorType broken;
    broken.name = "Quebrado";
    broken.parent = "Character";
    broken.setup = [](const Actor& actor, std::string& why) {
        actor.add<BoxColliderComponent>();
        why = "falhou de propósito";
        return false;
    };
    REQUIRE(scene.actorTypes().add(std::move(broken)));
    error.clear();
    Actor bad = createActor(scene, "Quebrado", {.name = "X"}, &error);
    CHECK_FALSE(bad.valid());
    CHECK(error.find("falhou de propósito") != std::string::npos);
    CHECK(scene.entityCount() == before);

    scene.beginPlay();
    error.clear();
    CHECK_FALSE(scene.world()->spawn("Quebrado", {}, &error).valid());
    CHECK_FALSE(scene.world()->spawn("NaoExiste", {}, &error).valid());
    CHECK(scene.entityCount() == before);
}

TEST_CASE("Registro de tipos: herança, embutidos protegidos e ciclos recusados") {
    Scene scene;
    ActorTypeRegistry& types = scene.actorTypes();
    CHECK(types.contains("PlayerCharacter"));
    CHECK(types.derivesFrom("PlayerCharacter", "Pawn"));
    CHECK_FALSE(types.derivesFrom("Pawn", "Character"));

    std::string error;
    ActorType replace;
    replace.name = "Character";
    replace.parent = "Actor";
    CHECK_FALSE(types.add(replace, &error));
    CHECK_FALSE(error.empty());

    ActorType orphan;
    orphan.name = "Orfao";
    orphan.parent = "TipoQueNaoExiste";
    CHECK_FALSE(types.add(orphan));

    ActorType npc;
    npc.name = "Guarda";
    npc.parent = "Character";
    npc.setup = [](const Actor& actor, std::string&) {
        actor.get<PawnComponent>().autoPossess = AutoPossess::AI;
        return true;
    };
    REQUIRE(types.add(npc));
    Actor guard = createActor(scene, "Guarda");
    REQUIRE(guard.valid());
    CHECK(guard.isA("Character"));
    CHECK(guard.isA("Pawn"));
    CHECK(Character::from(guard).valid());
    CHECK(guard.has<CapsuleColliderComponent>()); // montagem do pai veio antes
    CHECK(guard.get<PawnComponent>().autoPossess == AutoPossess::AI);
}

// ===========================================================================
// Pawn e Controller
// ===========================================================================

TEST_CASE("Possess/unpossess, posse dupla recusada, troca de Pawn e eventos") {
    Scene scene;
    auto log = registerRecorder(scene, "PawnGravador", "Pawn");
    scene.beginPlay();
    GameWorld& world = *scene.world();
    CHECK_FALSE(world.playerPawn().valid()); // cena vazia: ninguém

    PlayerController player = world.spawn<PlayerController>({.name = "Jogador1"});
    AIController ai = world.spawn<AIController>({.name = "IA"});
    Pawn first = Pawn::from(world.spawn("PawnGravador", {.name = "P1"}));
    Pawn second = Pawn::from(world.spawn("PawnGravador", {.name = "P2"}));
    REQUIRE(player);
    REQUIRE(ai);
    REQUIRE(first);
    REQUIRE(second);
    world.takePossessionEvents();

    CHECK(player.possess(first));
    CHECK(player.pawn() == first);
    CHECK(first.controller() == player);
    CHECK(first.possessed());
    CHECK(world.playerPawn() == first);
    CHECK(log->back() == "P1:possessedBy:Jogador1");

    std::string why;
    CHECK_FALSE(ai.possess(first, &why)); // já tem dono
    CHECK_FALSE(why.empty());
    CHECK(first.controller() == player);

    CHECK(player.possess(first)); // de novo: nada muda
    CHECK(first.get<PawnStateComponent>().possessions == 1);

    // Troca: solta o primeiro e assume o segundo.
    CHECK(player.possess(second));
    CHECK_FALSE(first.possessed());
    CHECK(second.controller() == player);
    CHECK(indexOf(*log, "P1:unpossessedBy:Jogador1") < indexOf(*log, "P2:possessedBy:Jogador1"));

    // Agora a IA pode ficar com o primeiro.
    CHECK(ai.possess(first));
    CHECK(first.controller() == ai);

    player.unpossess();
    CHECK_FALSE(second.possessed());
    CHECK_FALSE(player.pawn().valid());
    CHECK(second.command().move == glm::vec2(0.0f));

    const auto events = world.takePossessionEvents();
    REQUIRE(events.size() == 5); // P1+, P1-, P2+, P1+(IA), P2-
    CHECK(events[0].possessed);
    CHECK(events[0].pawn == first.id());
    CHECK_FALSE(events[1].possessed);
    CHECK(events[4].pawn == second.id());
    CHECK(world.takePossessionEvents().empty());
}

TEST_CASE("Pawn recusa controladores que não aceita") {
    Scene scene;
    scene.beginPlay();
    GameWorld& world = *scene.world();
    Pawn npcOnly = world.spawn<Pawn>();
    npcOnly.get<PawnComponent>().accept = PawnControllers::AI;
    PlayerController player = world.spawn<PlayerController>();
    std::string why;
    CHECK_FALSE(player.possess(npcOnly, &why));
    CHECK_FALSE(why.empty());
    AIController ai = world.spawn<AIController>();
    CHECK(ai.possess(npcOnly));
}

TEST_CASE("Pawn destruído enquanto possuído: o Controller fica livre") {
    Scene scene;
    auto log = registerRecorder(scene, "PawnGravador", "Pawn");
    scene.beginPlay();
    GameWorld& world = *scene.world();
    PlayerController player = world.spawn<PlayerController>({.name = "C"});
    Pawn pawn = Pawn::from(world.spawn("PawnGravador", {.name = "P"}));
    REQUIRE(player.possess(pawn));
    world.destroy(pawn);
    CHECK_FALSE(pawn.valid());
    CHECK(player.valid());
    CHECK_FALSE(player.pawn().valid());
    CHECK(player.get<ControllerStateComponent>().pawn == UUID::null());
    // Soltou antes do endPlay (o Pawn ainda era válido no callback).
    CHECK(indexOf(*log, "P:unpossessedBy:C") < indexOf(*log, "P:endPlay(destroyed)"));
    run(scene, 2); // nada pendurado
    Pawn other = world.spawn<Pawn>();
    CHECK(player.possess(other));
}

TEST_CASE("Controller destruído enquanto possui: o Pawn fica sem dono e para") {
    Scene scene;
    ground(scene);
    scene.beginPlay();
    GameWorld& world = *scene.world();
    PlayerController player = world.spawn<PlayerController>();
    Character hero = world.spawn<Character>({.name = "Herói", .position = {0, 0, 0.1f}});
    REQUIRE(player.possess(hero));
    run(scene, 20);
    run(scene, 20, {.moveX = 1.0f});
    CHECK(hero.velocity().x > 1.0f);

    scene.destroyEntity(player.entity()); // fora de etapa: na hora
    CHECK_FALSE(player.valid());
    CHECK_FALSE(hero.possessed());
    CHECK_FALSE(hero.controller().valid());
    run(scene, 60, {.moveX = 1.0f}); // a entrada não chega mais a ele
    CHECK(std::abs(hero.velocity().x) < 0.1f);
    CHECK(hero.mode() == MovementMode::Idle);
}

TEST_CASE("Pawn com autoPossess de IA ganha um AIController; de jogador, o do jogador") {
    Scene scene;
    ground(scene);
    Actor npc = createActor(scene, "Character", {.name = "NPC"});
    npc.get<PawnComponent>().autoPossess = AutoPossess::AI;
    createActor(scene, "PlayerController", {.name = "Controle"});
    Actor hero = createActor(scene, "PlayerCharacter", {.name = "Herói", .position = {3, 0, 0}});
    scene.beginPlay();
    GameWorld& world = *scene.world();
    const Controller npcController = Pawn::from(npc).controller();
    REQUIRE(npcController.valid());
    CHECK(npcController.kind() == ControllerKind::AI);
    CHECK(world.playerPawn() == Pawn::from(hero));
    CHECK(world.playerController().name() == "Controle");
    CHECK(PlayerCharacter::from(hero).valid());
    CHECK(countType(scene, "PlayerCharacter") == 1); // o GameMode usou o que já estava lá
}

// ===========================================================================
// Character
// ===========================================================================

namespace {

struct Arena {
    Scene scene;
    GameWorld* world = nullptr;
    PlayerController player;
    Character hero;

    explicit Arena(glm::vec3 start = {0, 0, 0.1f}) {
        ground(scene);
        scene.beginPlay();
        world = scene.world();
        player = world->spawn<PlayerController>();
        hero = world->spawn<Character>({.name = "Herói", .position = start});
        REQUIRE(hero.valid());
        REQUIRE(player.possess(hero));
        run(scene, 30); // assenta no chão
    }

    glm::vec3 position() const { return hero.position(); }
    void step(const PlayerInput& input = {}, int frames = 1) { run(scene, frames, input); }
};

PlayerInput sprinting(PlayerInput input) {
    input.actions.push_back({.name = "correr", .value = 1.0f, .held = true});
    return input;
}

} // namespace

TEST_CASE("Character: spawn físico, no chão, com cápsula e estado exposto") {
    Arena arena;
    CHECK(arena.hero.typeName() == "Character");
    CHECK(arena.hero.has<CapsuleColliderComponent>());
    CHECK(arena.hero.capsuleRadius() > 0.1f);
    CHECK(arena.hero.capsuleHeight() > 1.0f);
    CHECK_FALSE(arena.hero.movement().playerControlled); // quem manda é o Controller
    CHECK(arena.hero.grounded());
    CHECK(std::abs(arena.position().z) < 0.05f);
    CHECK(arena.hero.mode() == MovementMode::Idle);
    CHECK(glm::length(arena.hero.velocity()) < 0.05f);
}

TEST_CASE("Character: anda no chão, corre mais rápido, freia sem comando") {
    Arena walk;
    walk.step({.moveX = 1.0f}, 60);
    const float walked = walk.position().x;
    CHECK(walked > 3.0f);
    CHECK(walk.hero.mode() == MovementMode::Walking);
    CHECK(walk.hero.velocity().x == doctest::Approx(walk.hero.movement().runSpeed).epsilon(0.05));
    CHECK(walk.hero.desiredDirection().x == doctest::Approx(1.0f));

    Arena run;
    run.step(sprinting({.moveX = 1.0f}), 60);
    CHECK(run.position().x > walked + 1.5f);
    CHECK(run.hero.mode() == MovementMode::Sprinting);
    CHECK(run.hero.velocity().x == doctest::Approx(run.hero.movement().sprintSpeed).epsilon(0.05));

    walk.step({}, 30);
    CHECK(std::abs(walk.hero.velocity().x) < 0.05f);
    CHECK(walk.hero.mode() == MovementMode::Idle);
}

TEST_CASE("Character: salta e cai, com o modo acompanhando") {
    Arena arena;
    const float groundZ = arena.position().z;
    arena.step({.jumpPressed = true, .jumpHeld = true});
    arena.step({.jumpHeld = true}, 3);
    CHECK(arena.hero.mode() == MovementMode::Jumping);
    CHECK_FALSE(arena.hero.grounded());
    CHECK(arena.hero.velocity().z > 0.0f);
    float peak = groundZ;
    bool fell = false;
    for (int i = 0; i < 120; ++i) {
        arena.step({.jumpHeld = true});
        peak = std::max(peak, arena.position().z);
        fell = fell || arena.hero.mode() == MovementMode::Falling;
    }
    CHECK(peak > groundZ + 1.0f);
    CHECK(fell);
    CHECK(arena.hero.grounded());
    CHECK(arena.hero.mode() == MovementMode::Idle);
    CHECK(arena.hero.state()->jumps == 1);

    // launch: impulso vertical por código (sai do chão mesmo apoiado).
    arena.hero.launch(6.0f);
    arena.step({}, 5);
    CHECK(arena.position().z > groundZ + 0.3f);
}

TEST_CASE("Character: parede bloqueia, degrau baixo sobe, rampa sobe") {
    SUBCASE("parede") {
        Arena arena;
        box(arena.scene, "Parede", {3, 0, 2}, {1, 10, 4});
        arena.step({.moveX = 1.0f}, 180);
        CHECK(arena.position().x == doctest::Approx(2.5f - arena.hero.capsuleRadius()).epsilon(0.03));
        CHECK(std::abs(arena.hero.velocity().x) < 0.1f);
    }
    SUBCASE("degrau") {
        Arena arena;
        box(arena.scene, "Degrau", {11, 0, 0.1f}, {20, 10, 0.2f});
        arena.step({.moveX = 1.0f}, 120);
        CHECK(arena.position().x > 3.0f);
        CHECK(arena.position().z == doctest::Approx(0.2f).epsilon(0.05));
    }
    SUBCASE("rampa de 20 graus") {
        Arena arena;
        // Rampa subindo para +X a partir de x ~ 2.
        box(arena.scene, "Rampa", {7, 0, 0}, {10, 10, 1}, {0, -20, 0});
        arena.step({.moveX = 1.0f}, 120);
        // Pés na superfície inclinada: z = (meia espessura / cos 20°) + (x - 7) * tan 20°.
        const float x = arena.position().x;
        const float surface = 0.5f / std::cos(glm::radians(20.0f)) + (x - 7.0f) * std::tan(glm::radians(20.0f));
        CHECK(x > 8.0f);
        CHECK(arena.position().z > 1.0f);
        CHECK(arena.position().z == doctest::Approx(surface).epsilon(0.1));
        CHECK(arena.hero.grounded());
    }
}

TEST_CASE("Personagem antigo (sem Pawn) continua lendo a entrada direto") {
    Scene scene;
    ground(scene);
    Entity legacy = scene.createEntity("Jogador");
    legacy.get<TransformComponent>().position = {0, 0, 0.1f};
    CapsuleColliderComponent capsule;
    capsule.offset = {0, 0, 0.85f};
    legacy.add<CapsuleColliderComponent>(capsule);
    legacy.add<CharacterControllerComponent>();
    const std::size_t before = scene.entityCount();
    scene.beginPlay();
    CHECK(scene.entityCount() == before); // o GameMode não criou nada
    CHECK_FALSE(scene.world()->playerPawn().valid());
    run(scene, 30);
    run(scene, 60, {.moveX = 1.0f});
    CHECK(legacy.get<TransformComponent>().position.x > 3.0f);
}

// ===========================================================================
// AIController
// ===========================================================================

TEST_CASE("AIController: moveTo chega ao destino, setMove/jump/stop") {
    Scene scene;
    ground(scene);
    scene.beginPlay();
    GameWorld& world = *scene.world();
    AIController ai = world.spawn<AIController>();
    Character npc = world.spawn<Character>({.name = "NPC", .position = {0, 0, 0.1f}});
    REQUIRE(ai.possess(npc));
    run(scene, 20);

    ai.moveTo({6, 4, 0}, 0.5f);
    CHECK(ai.moveStatus() == MoveStatus::Moving);
    for (int i = 0; i < 300 && ai.moveStatus() != MoveStatus::Arrived; ++i) {
        run(scene, 1);
    }
    CHECK(ai.moveStatus() == MoveStatus::Arrived);
    run(scene, 30); // freia
    CHECK(glm::length(glm::vec2(npc.position()) - glm::vec2(6, 4)) < 1.0f);
    CHECK(npc.mode() == MovementMode::Idle);

    ai.setMove({-1, 0});
    ai.setSprint(true);
    run(scene, 30);
    CHECK(npc.velocity().x < -npc.movement().runSpeed); // correndo
    ai.stop();
    run(scene, 30);
    CHECK(glm::length(glm::vec2(npc.velocity())) < 0.1f);

    const float groundZ = npc.position().z;
    ai.jump();
    float peak = groundZ;
    for (int i = 0; i < 40; ++i) {
        run(scene, 1);
        peak = std::max(peak, npc.position().z);
    }
    CHECK(peak > groundZ + 0.5f);
    CHECK(npc.state()->jumps == 1); // um pulo só (pedido de uma vez)
}

// ===========================================================================
// GameMode e PlayerStart
// ===========================================================================

TEST_CASE("GameMode cria o PlayerCharacter no PlayerStart e a câmera passa a segui-lo") {
    Scene scene;
    ground(scene);
    Actor start = createActor(scene, "PlayerStart", {.name = "Início", .position = {5, -2, 0.1f}, .rotation = {0, 0, 90}});
    REQUIRE(start.has<PlayerStartComponent>());
    Entity camera = scene.createEntity("Câmera");
    camera.add<CameraComponent>();
    camera.get<CameraComponent>().target = start.id();
    scene.gameMode().policy = PlayerSpawnPolicy::Auto;

    scene.beginPlay();
    GameWorld& world = *scene.world();
    CHECK(world.gameModeStarted());
    const Pawn pawn = world.playerPawn();
    REQUIRE(pawn.valid());
    CHECK(pawn.typeName() == "PlayerCharacter");
    CHECK(PlayerCharacter::from(pawn).valid());
    CHECK(pawn.position().x == doctest::Approx(5.0f));
    CHECK(pawn.position().y == doctest::Approx(-2.0f));
    CHECK(pawn.rotation().z == doctest::Approx(90.0f));
    CHECK(world.playerController().valid());
    CHECK(camera.get<CameraComponent>().target == pawn.id());

    run(scene, 30);
    run(scene, 30, {.moveX = 1.0f});
    CHECK(pawn.position().x > 6.0f);
}

TEST_CASE("GameMode: sem PlayerStart") {
    SUBCASE("Auto sem início e sem jogador: não cria nada") {
        Scene scene;
        ground(scene);
        const std::size_t before = scene.entityCount();
        scene.beginPlay();
        CHECK(scene.entityCount() == before);
        CHECK_FALSE(scene.world()->playerPawn().valid());
    }
    SUBCASE("AtPlayerStart sem início: cria na origem") {
        Scene scene;
        ground(scene);
        scene.gameMode().policy = PlayerSpawnPolicy::AtPlayerStart;
        scene.beginPlay();
        const Pawn pawn = scene.world()->playerPawn();
        REQUIRE(pawn.valid());
        CHECK(pawn.position() == glm::vec3(0.0f));
    }
    SUBCASE("Disabled: nunca cria") {
        Scene scene;
        createActor(scene, "PlayerStart");
        scene.gameMode().policy = PlayerSpawnPolicy::Disabled;
        scene.beginPlay();
        CHECK_FALSE(scene.world()->playerPawn().valid());
        CHECK(countType(scene, "PlayerCharacter") == 0);
    }
}

TEST_CASE("GameMode: marca de início, Pawn padrão de outro tipo e tipo inválido") {
    Scene scene;
    ground(scene);
    createActor(scene, "PlayerStart", {.name = "A", .position = {1, 0, 0}});
    Actor checkpoint = createActor(scene, "PlayerStart", {.name = "B", .position = {9, 0, 0}});
    checkpoint.get<PlayerStartComponent>().tag = "checkpoint";
    scene.gameMode().startTag = "checkpoint";
    scene.gameMode().defaultPawn = "Character";
    scene.beginPlay();
    const Pawn pawn = scene.world()->playerPawn();
    REQUIRE(pawn.valid());
    CHECK(pawn.typeName() == "Character");
    CHECK(pawn.position().x == doctest::Approx(9.0f));

    Scene broken;
    createActor(broken, "PlayerStart");
    broken.gameMode().defaultPawn = "NaoExiste";
    const std::size_t before = broken.entityCount();
    broken.beginPlay();
    CHECK_FALSE(broken.world()->playerPawn().valid());
    CHECK(broken.entityCount() == before); // nem controlador órfão
}

TEST_CASE("GameMode não cria dois jogadores ao iniciar de novo") {
    Scene scene;
    ground(scene);
    createActor(scene, "PlayerStart", {.position = {2, 0, 0}});
    scene.beginPlay();
    REQUIRE(scene.world()->playerPawn().valid());
    scene.beginPlay(); // chamado de novo no meio do jogo: ignorado
    CHECK(countType(scene, "PlayerCharacter") == 1);
    CHECK(countType(scene, "PlayerController") == 1);

    // Parar e jogar de novo sem restaurar a cena: reaproveita o jogador que ficou.
    scene.endPlay();
    scene.beginPlay();
    CHECK(countType(scene, "PlayerCharacter") == 1);
    CHECK(countType(scene, "PlayerController") == 1);
    CHECK(scene.world()->playerPawn().valid());
}

TEST_CASE("GameMode com prefab como Pawn padrão") {
    FakeProject project;
    {
        Scene source;
        Actor hero = createActor(source, "PlayerCharacter", {.name = "HeróiPrefab"});
        hero.get<CharacterControllerComponent>().runSpeed = 3.0f;
        project.write("prefabs/heroi.izprefab", SceneSerializer::makePrefab(source, hero.entity(), "prefabs/heroi.izprefab"));
    }
    Scene scene;
    scene.setScriptLoader(project.loader());
    ground(scene);
    createActor(scene, "PlayerStart", {.position = {4, 0, 0}});
    scene.gameMode().defaultPawnPrefab = "prefabs/heroi.izprefab";
    scene.beginPlay();
    const Pawn pawn = scene.world()->playerPawn();
    REQUIRE(pawn.valid());
    CHECK(pawn.name() == "HeróiPrefab");
    CHECK(pawn.position().x == doctest::Approx(4.0f));
    CHECK(Character::from(pawn).movement().runSpeed == doctest::Approx(3.0f));
    CHECK(countType(scene, "PlayerCharacter") == 1);

    // spawnPrefab direto, com prefab que não existe: nada fica na cena.
    const std::size_t before = scene.entityCount();
    std::string error;
    CHECK_FALSE(scene.world()->spawnPrefab("prefabs/nada.izprefab", {}, &error).valid());
    CHECK_FALSE(error.empty());
    CHECK(scene.entityCount() == before);
}

// ===========================================================================
// Persistência e compatibilidade
// ===========================================================================

TEST_CASE("Salvar e carregar: componentes novos, GameMode e referência controlador→pawn") {
    Scene scene;
    Actor hero = createActor(scene, "PlayerCharacter", {.name = "Herói"});
    hero.get<CharacterControllerComponent>().sprintSpeed = 11.0f;
    hero.get<CharacterControllerComponent>().groundDeceleration = 25.0f;
    hero.get<ActorComponent>().lateTick = false;
    hero.get<PawnComponent>().accept = PawnControllers::Player;
    Actor controller = createActor(scene, "PlayerController", {.name = "Controle"});
    auto& settings = controller.get<ControllerComponent>();
    settings.pawn = hero.id();
    settings.followCamera = false;
    settings.actions.sprint = "turbo";
    Actor start = createActor(scene, "PlayerStart", {.name = "Início"});
    start.get<PlayerStartComponent>().tag = "porta";
    start.get<PlayerStartComponent>().enabled = false;
    scene.gameMode().policy = PlayerSpawnPolicy::AtPlayerStart;
    scene.gameMode().defaultPawn = "Character";
    scene.gameMode().defaultPawnPrefab = "prefabs/x.izprefab";
    scene.gameMode().playerController = "PlayerController";
    scene.gameMode().startTag = "porta";

    const std::string text = SceneSerializer::toString(scene);
    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, text));
    CHECK(loaded.gameMode() == scene.gameMode());

    const Actor hero2 = Actor::of(loaded, hero.id());
    REQUIRE(hero2.valid());
    CHECK(hero2.typeName() == "PlayerCharacter");
    CHECK(hero2.get<CharacterControllerComponent>().sprintSpeed == doctest::Approx(11.0f));
    CHECK(hero2.get<CharacterControllerComponent>().groundDeceleration == doctest::Approx(25.0f));
    CHECK_FALSE(hero2.get<ActorComponent>().lateTick);
    CHECK(hero2.get<PawnComponent>().autoPossess == AutoPossess::Player);
    CHECK(hero2.get<PawnComponent>().accept == PawnControllers::Player);
    const ControllerComponent settings2 = Actor::of(loaded, controller.id()).get<ControllerComponent>();
    CHECK(settings2.kind == ControllerKind::Player);
    CHECK(settings2.pawn == hero.id());
    CHECK_FALSE(settings2.followCamera);
    CHECK(settings2.actions.sprint == "turbo");
    CHECK(settings2.actions.jump == "pular");
    const PlayerStartComponent start2 = Actor::of(loaded, start.id()).get<PlayerStartComponent>();
    CHECK(start2.tag == "porta");
    CHECK_FALSE(start2.enabled);

    // Round-trip estável.
    CHECK(SceneSerializer::toString(loaded) == text);
}

TEST_CASE("Cena antiga (sem os campos novos) carrega com padrões compatíveis") {
    Scene scene;
    Entity legacy = scene.createEntity("Jogador");
    CharacterControllerComponent character;
    character.runSpeed = 4.0f;
    character.groundAcceleration = 30.0f;
    legacy.add<CharacterControllerComponent>(character);
    auto json = nlohmann::json::parse(SceneSerializer::toString(scene));
    json.erase("gameMode");
    bool stripped = false;
    for (auto& entity : json["entities"]) {
        if (entity["components"].contains("characterController")) {
            entity["components"]["characterController"].erase("sprintSpeed");
            entity["components"]["characterController"].erase("groundDeceleration");
            stripped = true;
        }
    }
    REQUIRE(stripped);
    CHECK(json["version"] == 2);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, json.dump()));
    CHECK(loaded.gameMode() == GameModeSettings{});
    const CharacterControllerComponent c = loaded.findByName("Jogador").get<CharacterControllerComponent>();
    CHECK(c.playerControlled);
    CHECK(c.groundDeceleration == doctest::Approx(30.0f)); // freava como acelerava
    CHECK(c.sprintSpeed == doctest::Approx(4.0f * 1.6f));
    CHECK_FALSE(loaded.findByName("Jogador").has<ActorComponent>());
}

TEST_CASE("Cena de exemplo do projeto e de teste continuam carregando e rodando") {
    Scene scene;
    std::string error;
    REQUIRE_MESSAGE(SceneSerializer::load(scene, IZI_SAMPLES_DIR "/demo/cenas/demo.izscene", &error), error);
    scene.beginPlay();
    run(scene, 30);
    CHECK(scene.world()->playerPawn().valid()); // o jogador da demo é um PlayerCharacter
    scene.endPlay();
}

TEST_CASE("Prefabs: instanciar remapeia o pawn do controlador e preserva o Actor") {
    Scene scene;
    // Personagem físico não pode ter pai: ele é a raiz, e o controlador vai como filho.
    CHECK_FALSE(createActor(scene, "PlayerCharacter", {.parent = createActor(scene, "Actor").id()}).valid());
    Actor hero = createActor(scene, "PlayerCharacter", {.name = "Herói"});
    Actor root = hero;
    Actor controller = createActor(scene, "PlayerController", {.name = "Controle", .parent = hero.id()});
    REQUIRE(hero.valid());
    REQUIRE(controller.valid());
    controller.get<ControllerComponent>().pawn = hero.id();
    const std::string prefab = SceneSerializer::makePrefab(scene, root.entity(), "prefabs/heroi.izprefab");

    Scene other;
    const auto roots = SceneSerializer::instantiatePrefab(other, prefab, "prefabs/heroi.izprefab");
    REQUIRE(roots.size() == 1);
    const Entity heroCopy = other.findByName("Herói");
    const Entity controllerCopy = other.findByName("Controle");
    REQUIRE(heroCopy);
    REQUIRE(controllerCopy);
    CHECK(heroCopy.get<IdComponent>().id != hero.id());
    CHECK(controllerCopy.get<ControllerComponent>().pawn == heroCopy.get<IdComponent>().id);
    CHECK(heroCopy.get<ActorComponent>().type == "PlayerCharacter");

    // Duplicar também remapeia (o par copiado aponta para a cópia).
    const Entity dup = other.duplicateEntity(roots[0]);
    REQUIRE(dup);
    bool remapped = false;
    for (auto [e, c] : other.registry().view<ControllerComponent>().each()) {
        if (Entity(e, &other.registry()).get<IdComponent>().id != controllerCopy.get<IdComponent>().id) {
            const Entity pawn = other.findById(c.pawn);
            remapped = pawn && pawn.get<IdComponent>().id != heroCopy.get<IdComponent>().id;
        }
    }
    CHECK(remapped);

    // E o par instanciado se encontra no jogo.
    other.beginPlay();
    CHECK(other.world()->playerPawn().name() == "Herói");
}

// ===========================================================================
// Lua
// ===========================================================================

TEST_CASE("Lua: spawn, posse, IA, tipo e callbacks de posse") {
    FakeProject project;
    project.write("scripts/diretor.lua", R"(
local D = {}
function D:start()
    local npc = scene.spawn("Character", 0, 3, 0.1)
    npc:setName("npc")
    self.ai = scene.spawn("AIController")
    local ok, why = self.ai:possess(npc)
    assert(ok, why)
    assert(npc:isA("Pawn") and npc:actorType() == "Character")
    assert(npc:controller() == self.ai)
    assert(self.ai:pawn() == npc)
    self.ai:moveTo(4, 3, 0.5)
    self.npc = npc
    local hero = scene.player()
    assert(hero and hero:actorType() == "PlayerCharacter")
    assert(scene.playerController():pawn() == hero)
    local refused, reason = scene.playerController():possess(npc)
    assert(not refused and type(reason) == "string")
end
function D:update(dt)
    if self.ai:moveStatus() == "arrived" and not self.done then
        self.done = true
        self.entity:setName("chegou:" .. self.npc:movementMode())
        self.ai:unpossess()
    end
end
return D
)");
    project.write("scripts/heroi.lua", R"(
local H = {}
function H:onPossessed(controller)
    self.entity:setName("possuido")
end
function H:onUnpossessed(controller)
    self.entity:setName("solto")
end
return H
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    ground(scene);
    createActor(scene, "PlayerStart", {.position = {0, -3, 0.1f}});
    Entity director = scene.createEntity("Diretor");
    director.add<ScriptComponent>(script("scripts/diretor.lua"));
    scene.gameMode().defaultPawnPrefab = "";
    scene.beginPlay();
    REQUIRE(scene.scripts());
    const Pawn hero = scene.world()->playerPawn();
    REQUIRE(hero.valid());
    hero.add<ScriptComponent>(script("scripts/heroi.lua"));

    run(scene, 2);
    CHECK(scene.scripts()->failedCount() == 0);
    // O herói ganhou o script depois da posse: troque de dono para gerar eventos.
    const PlayerController pc = scene.world()->playerController();
    pc.unpossess();
    run(scene, 1);
    CHECK(hero.name() == "solto");
    CHECK(pc.possess(hero));
    run(scene, 1);
    CHECK(hero.name() == "possuido");

    for (int i = 0; i < 300 && director.get<NameComponent>().name == "Diretor"; ++i) {
        run(scene, 1);
    }
    CHECK(director.get<NameComponent>().name.rfind("chegou:", 0) == 0);
    const Entity npc = scene.findByName("npc");
    REQUIRE(npc);
    CHECK(glm::length(glm::vec2(npc.get<TransformComponent>().position) - glm::vec2(4, 3)) < 1.0f);
    CHECK_FALSE(Pawn::from(Actor::of(scene, npc)).possessed());
    CHECK(scene.scripts()->failedCount() == 0);
}

TEST_CASE("Lua: scene.spawn fora do jogo e tipo desconhecido dão erro claro") {
    FakeProject project;
    project.write("scripts/ruim.lua", R"(
local R = {}
function R:start()
    local ok, err = pcall(scene.spawn, "TipoQueNaoExiste")
    assert(not ok and string.find(err, "TipoQueNaoExiste"))
    local ok2, err2 = pcall(function() self.entity:moveTo(1, 1) end)
    assert(not ok2 and string.find(err2, "IA"))
    assert(self.entity:actorType() == nil)
    assert(self.entity:command() == nil)
    self.entity:setName("ok")
end
return R
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = scene.createEntity("X");
    e.add<ScriptComponent>(script("scripts/ruim.lua"));
    scene.beginPlay();
    run(scene, 1);
    CHECK(e.get<NameComponent>().name == "ok");
    CHECK(scene.scripts()->failedCount() == 0);
}

// ===========================================================================
// Exemplo completo (spec §9): cena, PlayerStart, Pawn padrão, jogo, spawn extra,
// posse/troca e movimento + pulo do PlayerCharacter.
// ===========================================================================

TEST_CASE("Exemplo completo do gameplay framework") {
    // 1. Cena
    Scene scene;
    ground(scene);
    // 2. PlayerStart
    createActor(scene, "PlayerStart", {.name = "Início", .position = {0, 0, 0.1f}});
    // 3. Pawn padrão
    scene.gameMode().defaultPawn = "PlayerCharacter";
    scene.gameMode().playerController = "PlayerController";
    // 4. Play
    scene.beginPlay();
    GameWorld& world = *scene.world();
    PlayerController controller = world.playerController();
    REQUIRE(controller.valid());
    const PlayerCharacter hero = PlayerCharacter::from(controller.pawn());
    REQUIRE(hero.valid());
    run(scene, 30);
    // 5. Spawn de outro Actor (uma caixa física) e de outro Pawn
    Actor crate = world.spawn("Actor", {.name = "Caixa", .position = {0, 5, 2}});
    crate.add<BoxColliderComponent>();
    crate.add<RigidBodyComponent>();
    Character buddy = world.spawn<Character>({.name = "Parceiro", .position = {-4, 0, 0.1f}});
    REQUIRE(crate.valid());
    REQUIRE(buddy.valid());
    // 6. Possuir outro Pawn e voltar
    CHECK(controller.possess(buddy));
    CHECK_FALSE(hero.possessed());
    run(scene, 30, {.moveX = -1.0f});
    CHECK(buddy.position().x < -5.0f);
    CHECK(hero.position().x == doctest::Approx(0.0f).epsilon(0.05)); // parado sem dono
    controller.unpossess();
    CHECK_FALSE(buddy.possessed());
    CHECK(controller.possess(hero));
    // 7. Andar e pular com o PlayerCharacter
    run(scene, 60, {.moveX = 1.0f});
    CHECK(hero.position().x > 3.0f);
    const float groundZ = hero.position().z;
    run(scene, 1, {.jumpPressed = true, .jumpHeld = true});
    float peak = groundZ;
    for (int i = 0; i < 90; ++i) {
        run(scene, 1, {.jumpHeld = true});
        peak = std::max(peak, hero.position().z);
    }
    CHECK(peak > groundZ + 1.0f);
    CHECK(hero.grounded());
    // A caixa caiu no chão (física de verdade).
    CHECK(crate.position().z < 1.0f);
    scene.endPlay();
    CHECK(scene.world() == nullptr);
}

TEST_CASE("Gatilho \"Jogador\" reconhece o Pawn possuído pelo jogador, não o da IA") {
    FakeProject project;
    project.write("scripts/marca.lua", R"(
local M = {}
function M:onEnter(quem)
    self.entity:setName("entrou:" .. quem:name())
end
return M
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    ground(scene);
    Entity zone = scene.createEntity("Zona");
    zone.get<TransformComponent>().position = {3, 0, 1};
    TriggerComponent trigger;
    trigger.target = TriggerTarget::Player;
    zone.add<TriggerComponent>(trigger);
    zone.add<ScriptComponent>(script("scripts/marca.lua"));
    scene.beginPlay();
    GameWorld& world = *scene.world();
    AIController ai = world.spawn<AIController>();
    Character npc = world.spawn<Character>({.name = "NPC", .position = {0, 0, 0.1f}});
    REQUIRE(ai.possess(npc));
    ai.setMove({1, 0});
    run(scene, 60);
    CHECK(npc.position().x > 3.0f); // passou pela zona
    CHECK(zone.get<NameComponent>().name == "Zona");

    ai.unpossess();
    PlayerController player = world.spawn<PlayerController>();
    Character hero = world.spawn<Character>({.name = "Herói", .position = {0, 2, 0.1f}});
    REQUIRE(player.possess(hero));
    run(scene, 10);
    run(scene, 60, {.moveX = 1.0f, .moveY = -1.0f});
    CHECK(zone.get<NameComponent>().name == "entrou:Herói");
}

TEST_CASE("Mover o prefab do Pawn padrão atualiza o GameMode") {
    Scene scene;
    scene.gameMode().defaultPawnPrefab = "prefabs/heroi.izprefab";
    CHECK(remapAssetReferences(scene, "prefabs", "personagens") == 1);
    CHECK(scene.gameMode().defaultPawnPrefab == "personagens/heroi.izprefab");
}
