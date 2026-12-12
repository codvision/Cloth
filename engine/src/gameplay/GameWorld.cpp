#include "izi/gameplay/GameWorld.h"

#include "izi/core/Log.h"
#include "izi/scene/CameraRig.h"
#include "izi/scene/InputMap.h"
#include "izi/scene/Scene.h"
#include "izi/scene/SceneSerializer.h"
#include "izi/script/ScriptRuntime.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <unordered_set>

namespace izi {

// Etapa em andamento: destruições pedidas dentro dela esperam o fim. O lixo (comportamentos
// de Actors apagados no meio de um callback) só é solto quando nenhuma etapa está rodando.
struct GameWorld::Phase {
    explicit Phase(GameWorld& world) : world_(world) { ++world_.depth_; }
    ~Phase() {
        if (--world_.depth_ == 0) {
            world_.graveyard_.clear();
        }
    }
    Phase(const Phase&) = delete;
    Phase& operator=(const Phase&) = delete;

private:
    GameWorld& world_;
};

GameWorld::GameWorld(Scene& scene) : scene_(&scene) {}

GameWorld::~GameWorld() = default;

const ActorTypeRegistry& GameWorld::types() const {
    return scene_->actorTypes();
}

Actor GameWorld::wrap(entt::entity handle) const {
    return Actor::of(*scene_, handle);
}

Actor GameWorld::wrap(UUID id) const {
    return Actor::of(*scene_, id);
}

// ---------------------------------------------------------------------------
// Entrada no jogo
// ---------------------------------------------------------------------------

// Um Actor entra no jogo: estado, comportamento, onSpawn e (fora do início) beginPlay.
void GameWorld::enter(entt::entity handle, std::vector<UUID>* pendingBegin) {
    entt::registry& registry = scene_->registry();
    if (!registry.valid(handle) || !registry.all_of<ActorComponent>(handle) ||
        registry.all_of<ActorStateComponent>(handle)) {
        return;
    }
    registry.emplace<ActorStateComponent>(handle);
    const Actor actor = wrap(handle);
    const std::string type = registry.get<ActorComponent>(handle).type;
    if (!types().find(type)) {
        log::warn("Actor \"{}\": tipo \"{}\" não está registrado neste executável; fica sem comportamento",
                  actor.name(), type);
    } else if (std::unique_ptr<ActorBehavior> behavior = types().createBehavior(type)) {
        behaviors_[actor.id()] = std::move(behavior);
        order_.push_back(actor.id());
    }

    registry.get<ActorStateComponent>(handle).spawned = true;
    if (ActorBehavior* b = behavior(actor)) {
        Phase phase(*this);
        b->onSpawn(actor);
    }
    if (const Pawn pawn = Pawn::from(actor); pawn && !starting_) {
        autoPossess(pawn);
    }
    if (pendingBegin) {
        pendingBegin->push_back(actor.id());
    } else {
        callBeginPlay(actor.id());
    }
}

void GameWorld::callBeginPlay(UUID id) {
    const Actor actor = wrap(id);
    auto* state = actor.tryGet<ActorStateComponent>();
    if (!state || state->begun || state->ended || actor.pendingDestroy()) {
        return;
    }
    state->begun = true;
    if (ActorBehavior* b = behavior(actor)) {
        Phase phase(*this);
        b->beginPlay(actor);
    }
}

// Actors criados por fora do World (scripts, prefabs, createActor durante o jogo).
void GameWorld::discoverActors() {
    entt::registry& registry = scene_->registry();
    auto fresh = registry.view<ActorComponent>(entt::exclude<ActorStateComponent>);
    if (fresh.begin() == fresh.end()) {
        return;
    }
    scene_->prepareRuntimeState(); // estado de Pawn, Controller, personagem antes do onSpawn
    const std::vector<entt::entity> order = scene_->entities(); // cópia: onSpawn pode criar mais
    for (const entt::entity handle : order) {
        if (registry.valid(handle) && registry.all_of<ActorComponent>(handle) &&
            !registry.all_of<ActorStateComponent>(handle)) {
            enter(handle, starting_ ? &pendingBegin_ : nullptr);
        }
    }
}

void GameWorld::beginPlay() {
    if (starting_ || gameModeStarted_) {
        return; // uma vez só
    }
    Phase phase(*this);
    starting_ = true;
    // 1. onSpawn de todos os Actors da cena, na ordem dela.
    discoverActors();
    // 2. GameMode (Pawn do jogador), controladores com Pawn escolhido, posse automática.
    startGameMode();
    possessPlacedControllers();
    for (const entt::entity handle : std::vector<entt::entity>(scene_->entities())) {
        if (const Pawn pawn = Pawn::from(wrap(handle))) {
            autoPossess(pawn);
        }
    }
    starting_ = false;
    // 3. beginPlay de todos, na ordem em que entraram.
    const std::vector<UUID> pending = std::exchange(pendingBegin_, {});
    for (const UUID id : pending) {
        callBeginPlay(id);
    }
}

// ---------------------------------------------------------------------------
// Etapas do quadro
// ---------------------------------------------------------------------------
void GameWorld::runCallbacks(Callback callback, float dt) {
    if (order_.empty()) {
        return;
    }
    Phase phase(*this);
    const std::vector<UUID> snapshot = order_; // criados agora só entram no próximo quadro
    for (const UUID id : snapshot) {
        const Actor actor = wrap(id);
        const auto* state = actor.tryGet<ActorStateComponent>();
        if (!state || !state->begun || state->ended || actor.pendingDestroy()) {
            continue;
        }
        const ActorComponent& settings = actor.get<ActorComponent>();
        ActorBehavior* b = behavior(actor);
        if (!b) {
            continue;
        }
        switch (callback) {
        case Callback::Tick:
            if (settings.tick) {
                b->tick(actor, dt);
            }
            break;
        case Callback::FixedTick:
            if (settings.fixedTick) {
                b->fixedTick(actor, dt);
            }
            break;
        case Callback::LateTick:
            if (settings.lateTick) {
                b->lateTick(actor, dt);
            }
            break;
        }
    }
}

void GameWorld::update(float dt, const PlayerInput& input) {
    if (!scene_->scripts()) {
        possessionEvents_.clear(); // ninguém para ouvir: não acumula
    }
    {
        Phase phase(*this);
        discoverActors();
        validateLinks();
        updateControllers(dt, input);
        runCallbacks(Callback::Tick, dt);
    }
    flushDestroyQueue();
}

void GameWorld::fixedUpdate(float dt) {
    {
        Phase phase(*this);
        discoverActors();
        validateLinks();
        runCallbacks(Callback::FixedTick, dt);
    }
    flushDestroyQueue();
}

void GameWorld::lateUpdate(float dt) {
    {
        Phase phase(*this);
        runCallbacks(Callback::LateTick, dt);
    }
    flushDestroyQueue();
}

void GameWorld::endPlay() {
    if (ending_) {
        return;
    }
    ending_ = true;
    Phase phase(*this);
    entt::registry& registry = scene_->registry();
    for (const entt::entity handle : std::vector<entt::entity>(scene_->entities())) {
        const Actor actor = wrap(handle);
        auto* state = actor.tryGet<ActorStateComponent>();
        if (!state || !state->begun || state->ended) {
            continue;
        }
        state->ended = true;
        if (ActorBehavior* b = behavior(actor)) {
            b->endPlay(actor, EndPlayReason::EndOfPlay);
        }
    }
    destroyQueue_.clear(); // o jogo acabou: o que estava pendente some junto com o estado
    for (auto [e, pawn] : registry.view<PawnStateComponent>().each()) {
        pawn.controller = UUID::null();
        pawn.byPlayer = false;
        pawn.command = {};
    }
    for (auto [e, controller] : registry.view<ControllerStateComponent>().each()) {
        controller.pawn = UUID::null();
    }
    for (auto& [id, b] : behaviors_) {
        graveyard_.push_back(std::move(b));
    }
    behaviors_.clear();
    order_.clear();
}

// ---------------------------------------------------------------------------
// Criar e destruir
// ---------------------------------------------------------------------------
Actor GameWorld::spawn(std::string_view type, const SpawnParams& params, std::string* error) {
    if (ending_) {
        if (error) {
            *error = "o jogo está terminando";
        }
        return {};
    }
    const Actor actor = createActor(*scene_, type, params, error);
    if (!actor) {
        return {};
    }
    scene_->prepareRuntimeState(); // estado do personagem, do Pawn etc. já na volta do spawn
    enter(actor.handle(), starting_ ? &pendingBegin_ : nullptr);
    return actor;
}

Actor GameWorld::spawnPrefab(const std::string& path, const SpawnParams& params, std::string* error) {
    const auto failWith = [&](std::string message) {
        if (error) {
            *error = std::move(message);
        }
        return Actor{};
    };
    if (ending_) {
        return failWith("o jogo está terminando");
    }
    const ScriptLoader& loader = scene_->fileLoader();
    const std::optional<std::string> text = loader ? loader.load(path) : std::nullopt;
    if (!text) {
        return failWith(std::format("prefab \"{}\" não encontrado", path));
    }
    std::string reason;
    const std::vector<Entity> roots = SceneSerializer::instantiatePrefab(*scene_, *text, path, &reason);
    if (roots.empty()) {
        return failWith(reason.empty() ? std::format("prefab \"{}\" vazio", path) : reason);
    }
    // Um Actor é uma entidade só: prefabs com várias raízes não valem aqui.
    if (roots.size() != 1) {
        for (Entity root : roots) {
            scene_->destroyEntity(root);
        }
        return failWith(std::format("prefab \"{}\" tem {} raízes; um Actor precisa de uma", path, roots.size()));
    }
    Entity root = roots.front();
    if (!params.parent.isNull()) {
        Entity parent = scene_->findById(params.parent);
        if (!parent || !scene_->setParent(root, parent, false)) {
            scene_->destroyEntity(root);
            return failWith("não dá para pôr o prefab como filho do pai pedido");
        }
    }
    auto& transform = root.get<TransformComponent>();
    transform.position = params.position;
    transform.rotation = params.rotation;
    if (params.scale != glm::vec3(1.0f)) {
        transform.scale = params.scale;
    }
    if (!params.name.empty()) {
        root.name() = params.name;
    }
    if (!root.has<ActorComponent>()) {
        ActorComponent component;
        component.type = root.has<PawnComponent>() && root.has<CharacterControllerComponent>() ? "Character"
                         : root.has<PawnComponent>()                                         ? "Pawn"
                                                                                              : "Actor";
        root.add<ActorComponent>(component);
    }
    scene_->prepareRuntimeState();
    enter(root.handle(), starting_ ? &pendingBegin_ : nullptr);
    return wrap(root.handle());
}

void GameWorld::destroy(const Actor& actor) {
    if (!actor.valid() || actor.scene() != scene_) {
        return;
    }
    if (depth_ > 0) {
        if (!actor.pendingDestroy()) {
            actor.add<PendingDestroyComponent>();
            destroyQueue_.push_back(actor.id());
        }
        return;
    }
    scene_->destroyEntity(actor.entity());
}

void GameWorld::flushDestroyQueue() {
    if (flushing_) {
        return;
    }
    flushing_ = true;
    // Um endPlay pode pedir mais destruições: algumas rodadas, com limite.
    for (int round = 0; round < 8 && !destroyQueue_.empty(); ++round) {
        const std::vector<UUID> queue = std::exchange(destroyQueue_, {});
        for (const UUID id : queue) {
            if (Entity entity = scene_->findById(id)) {
                scene_->destroyEntity(entity);
            }
        }
    }
    flushing_ = false;
    if (!destroyQueue_.empty()) {
        log::warn("Actors: destruições em cadeia demais num quadro; o resto fica para o próximo");
    }
}

void GameWorld::entitiesDestroying(std::span<const entt::entity> handles) {
    Phase phase(*this); // pedidos de destruição feitos nos endPlay esperam o fim deste
    for (const entt::entity handle : handles) {
        const Actor actor = wrap(handle);
        if (!actor) {
            continue;
        }
        // Posse: os dois lados ficam sabendo antes de a entidade sumir.
        if (const Pawn pawn = Pawn::from(actor)) {
            if (const Controller owner = pawn.controller()) {
                unlink(owner, pawn);
            }
        }
        if (const Controller controller = Controller::from(actor)) {
            if (const Pawn pawn = controller.pawn()) {
                unlink(controller, pawn);
            }
        }
        auto* state = actor.tryGet<ActorStateComponent>();
        if (state && state->begun && !state->ended) {
            state->ended = true;
            if (ActorBehavior* b = behavior(actor)) {
                b->endPlay(actor, EndPlayReason::Destroyed);
            }
        }
        if (const auto it = behaviors_.find(actor.id()); it != behaviors_.end()) {
            graveyard_.push_back(std::move(it->second)); // o callback em andamento pode ser dele
            behaviors_.erase(it);
            std::erase(order_, actor.id());
        }
    }
}

void GameWorld::entitiesDestroyed() {
    if (depth_ == 0 && !flushing_) {
        flushDestroyQueue();
    }
}

ActorBehavior* GameWorld::behavior(const Actor& actor) const {
    const auto it = behaviors_.find(actor.id());
    return it == behaviors_.end() || !actor.valid() ? nullptr : it->second.get();
}

std::vector<PossessionEvent> GameWorld::takePossessionEvents() {
    return std::exchange(possessionEvents_, {});
}

// ---------------------------------------------------------------------------
// Posse
// ---------------------------------------------------------------------------
bool GameWorld::possess(const Controller& controller, const Pawn& pawn, std::string* why) {
    const auto failWith = [&](std::string message) {
        if (why) {
            *why = std::move(message);
        }
        return false;
    };
    if (!controller || controller.scene() != scene_) {
        return failWith("controlador inválido");
    }
    if (!pawn || pawn.scene() != scene_) {
        return failWith("o alvo não é um Pawn desta cena");
    }
    if (controller.pendingDestroy() || pawn.pendingDestroy()) {
        return failWith("Actor com destruição pendente");
    }
    const PawnControllers accept = pawn.get<PawnComponent>().accept;
    const ControllerKind kind = controller.kind();
    if ((accept == PawnControllers::Player && kind != ControllerKind::Player) ||
        (accept == PawnControllers::AI && kind != ControllerKind::AI)) {
        return failWith(std::format("\"{}\" só aceita {}", pawn.name(), pawnControllersLabel(accept)));
    }
    const Controller owner = pawn.controller();
    if (owner == controller) {
        return true; // já é dele
    }
    if (owner) {
        return failWith(std::format("\"{}\" já é controlado por \"{}\"", pawn.name(), owner.name()));
    }
    scene_->prepareRuntimeState();
    auto* pawnState = pawn.tryGet<PawnStateComponent>();
    auto* controllerState = controller.tryGet<ControllerStateComponent>();
    if (!pawnState || !controllerState) {
        return failWith("a posse só existe durante o jogo");
    }

    const Pawn previous = controller.pawn();
    if (previous) {
        unlink(controller, previous);
        controllerState = controller.tryGet<ControllerStateComponent>();
        pawnState = pawn.tryGet<PawnStateComponent>();
        if (!controllerState || !pawnState || !pawn || !controller) {
            return failWith("o controlador ou o Pawn sumiu ao soltar o anterior");
        }
    }
    controllerState->pawn = pawn.id();
    pawnState->controller = controller.id();
    pawnState->byPlayer = controller.kind() == ControllerKind::Player;
    pawnState->command = {};
    ++pawnState->possessions;
    if (auto* character = pawn.tryGet<CharacterStateComponent>()) {
        character->moveInput = glm::vec2(0.0f);
        character->jumpHeld = false;
        character->inputYawReady = false; // a base da entrada adota a câmera de novo
    }
    possessionEvents_.push_back({pawn.id(), controller.id(), true});
    if (kind == ControllerKind::Player && controller.get<ControllerComponent>().followCamera) {
        followWithCamera(pawn, previous);
    }
    {
        Phase phase(*this);
        if (ActorBehavior* b = behavior(pawn)) {
            b->onPossessed(pawn, controller);
        }
        if (ActorBehavior* b = behavior(controller)) {
            b->onPossess(controller, pawn);
        }
    }
    return true;
}

void GameWorld::unpossess(const Controller& controller) {
    if (!controller || controller.scene() != scene_) {
        return;
    }
    if (const Pawn pawn = controller.pawn()) {
        unlink(controller, pawn);
    } else if (auto* state = controller.tryGet<ControllerStateComponent>()) {
        state->pawn = UUID::null();
    }
}

void GameWorld::unlink(const Controller& controller, const Pawn& pawn) {
    if (auto* state = controller.tryGet<ControllerStateComponent>()) {
        state->pawn = UUID::null();
    }
    if (auto* state = pawn.tryGet<PawnStateComponent>()) {
        if (state->controller == controller.id()) {
            state->controller = UUID::null();
            state->byPlayer = false;
        }
        state->command = {};
    }
    possessionEvents_.push_back({pawn.id(), controller.id(), false});
    Phase phase(*this);
    if (ActorBehavior* b = behavior(pawn)) {
        b->onUnpossessed(pawn, controller);
    }
    if (ActorBehavior* b = behavior(controller)) {
        b->onUnpossess(controller, pawn);
    }
}

// Ligações cujo outro lado sumiu (apagado por fora, componente removido): soltam.
void GameWorld::validateLinks() {
    entt::registry& registry = scene_->registry();
    for (auto [e, state] : registry.view<ControllerStateComponent>().each()) {
        if (state.pawn.isNull()) {
            continue;
        }
        const Pawn pawn = Pawn::from(wrap(state.pawn));
        const auto* pawnState = pawn ? pawn.tryGet<PawnStateComponent>() : nullptr;
        if (!pawnState || pawnState->controller != registry.get<IdComponent>(e).id) {
            possessionEvents_.push_back({state.pawn, registry.get<IdComponent>(e).id, false});
            state.pawn = UUID::null();
        }
    }
    for (auto [e, state] : registry.view<PawnStateComponent>().each()) {
        if (state.controller.isNull()) {
            continue;
        }
        const Controller controller = Controller::from(wrap(state.controller));
        const auto* controllerState = controller ? controller.tryGet<ControllerStateComponent>() : nullptr;
        if (!controllerState || controllerState->pawn != registry.get<IdComponent>(e).id) {
            possessionEvents_.push_back({registry.get<IdComponent>(e).id, state.controller, false});
            state.controller = UUID::null();
            state.byPlayer = false;
            state.command = {};
        }
    }
}

// A câmera principal passa a seguir o novo Pawn se seguia o anterior, um Início do jogador
// ou nada (uma câmera apontada para outra coisa de propósito fica como está).
void GameWorld::followWithCamera(const Pawn& pawn, const Pawn& previous) {
    entt::registry& registry = scene_->registry();
    for (const entt::entity handle : scene_->entities()) {
        auto* camera = registry.try_get<CameraComponent>(handle);
        if (!camera || !camera->primary) {
            continue;
        }
        const entt::entity current = scene_->handleOf(camera->target);
        const bool free = camera->target.isNull() || current == entt::null ||
                          registry.all_of<PlayerStartComponent>(current) ||
                          (previous && camera->target == previous.id());
        if (free && camera->target != pawn.id()) {
            camera->target = pawn.id();
            if (auto* state = registry.try_get<CameraStateComponent>(handle)) {
                state->cut = true; // troca de Pawn: corte seco, sem viajar pela fase
            }
        }
        return; // só a principal
    }
}

void GameWorld::autoPossess(const Pawn& pawn) {
    if (!pawn || pawn.possessed()) {
        return;
    }
    switch (pawn.get<PawnComponent>().autoPossess) {
    case AutoPossess::Disabled:
        return;
    case AutoPossess::Player: {
        // Durante o jogo: só se o controlador do jogador estiver livre.
        const PlayerController player = playerController();
        if (player && !player.pawn()) {
            possess(player, pawn);
        }
        return;
    }
    case AutoPossess::AI: {
        SpawnParams params;
        params.name = std::format("IA de {}", pawn.name());
        std::string error;
        const Controller ai = Controller::from(spawn(AIController::kTypeName, params, &error));
        if (!ai) {
            log::warn("Não foi possível criar a IA de \"{}\": {}", pawn.name(), error);
            return;
        }
        if (std::string why; !possess(ai, pawn, &why)) {
            log::warn("A IA não pôde possuir \"{}\": {}", pawn.name(), why);
            destroy(ai);
        }
        return;
    }
    }
}

// ---------------------------------------------------------------------------
// Controladores: entrada -> comando do Pawn
// ---------------------------------------------------------------------------
namespace {

PawnCommand commandFromInput(const PlayerInput& input, const ControllerActions& actions) {
    PawnCommand command;
    const auto value = [&](const std::string& name) {
        const ActionState* state = input.action(name);
        return state ? state->value : 0.0f;
    };
    // As ações embutidas já vêm combinadas (teclas valem mais que o analógico); outras
    // ações somam pelo valor.
    if (actions.right == InputMap::kRight && actions.left == InputMap::kLeft) {
        command.move.x = input.moveX;
    } else {
        command.move.x = std::clamp(value(actions.right) - value(actions.left), -1.0f, 1.0f);
    }
    if (actions.forward == InputMap::kForward && actions.back == InputMap::kBack) {
        command.move.y = input.moveY;
    } else {
        command.move.y = std::clamp(value(actions.forward) - value(actions.back), -1.0f, 1.0f);
    }
    if (const ActionState* jump = input.action(actions.jump)) {
        command.jumpPressed = jump->pressed;
        command.jumpHeld = jump->held;
    } else if (actions.jump == InputMap::kJump) {
        command.jumpPressed = input.jumpPressed; // entrada montada à mão (testes, replays)
        command.jumpHeld = input.jumpHeld;
    }
    if (const ActionState* sprint = input.action(actions.sprint)) {
        command.sprint = sprint->held;
    }
    if (const ActionState* interact = input.action(actions.interact)) {
        command.interactPressed = interact->pressed;
        command.interactHeld = interact->held;
    } else if (actions.interact == InputMap::kAction) {
        command.interactPressed = input.actionPressed;
        command.interactHeld = input.actionHeld;
    }
    command.cameraRelative = true;
    return command;
}

} // namespace

void GameWorld::updateControllers(float dt, const PlayerInput& input) {
    (void)dt;
    entt::registry& registry = scene_->registry();
    // Sem dono, o comando fica zerado: o Pawn para.
    for (auto [e, pawn] : registry.view<PawnStateComponent>().each()) {
        pawn.command = {};
    }
    for (const entt::entity handle : scene_->entities()) { // ordem da cena: determinístico
        const auto* settings = registry.try_get<ControllerComponent>(handle);
        auto* state = registry.try_get<ControllerStateComponent>(handle);
        if (!settings || !state || state->pawn.isNull() || registry.all_of<PendingDestroyComponent>(handle)) {
            continue;
        }
        const Pawn pawn = Pawn::from(wrap(state->pawn));
        auto* pawnState = pawn ? pawn.tryGet<PawnStateComponent>() : nullptr;
        if (!pawnState) {
            continue;
        }
        if (settings->kind == ControllerKind::Player) {
            pawnState->command = commandFromInput(input, settings->actions);
            continue;
        }
        // IA: o comando fica valendo; moveTo anda em linha reta até chegar.
        PawnCommand command = state->aiCommand;
        if (state->hasMoveTarget) {
            const glm::vec2 delta = glm::vec2(state->moveTarget) - glm::vec2(pawn.worldPosition());
            const float distance = glm::length(delta);
            if (distance <= state->acceptRadius) {
                state->hasMoveTarget = false;
                state->aiCommand.move = glm::vec2(0.0f);
                state->moveStatus = MoveStatus::Arrived;
                command.move = glm::vec2(0.0f);
            } else {
                command.move = delta / distance;
                state->moveStatus = MoveStatus::Moving;
            }
        }
        command.cameraRelative = false;
        command.jumpPressed = std::exchange(state->jumpRequested, false);
        command.jumpHeld = command.jumpPressed;
        pawnState->command = command;
    }
}

// ---------------------------------------------------------------------------
// GameMode
// ---------------------------------------------------------------------------
PlayerController GameWorld::playerController() const {
    const entt::registry& registry = scene_->registry();
    for (const entt::entity handle : scene_->entities()) {
        const auto* c = registry.try_get<ControllerComponent>(handle);
        if (c && c->kind == ControllerKind::Player && !registry.all_of<PendingDestroyComponent>(handle)) {
            return PlayerController::from(wrap(handle));
        }
    }
    return {};
}

Pawn GameWorld::playerPawn() const {
    const PlayerController controller = playerController();
    return controller ? controller.pawn() : Pawn{};
}

Pawn GameWorld::spawnDefaultPawn(const SpawnParams& params) {
    const GameModeSettings& settings = scene_->gameMode();
    std::string error;
    Actor actor;
    if (!settings.defaultPawnPrefab.empty()) {
        actor = spawnPrefab(settings.defaultPawnPrefab, params, &error);
        if (actor && !actor.has<PawnComponent>()) {
            // Prefab de um personagem antigo (sem Pawn): vira Pawn para o controlador mandar.
            if (actor.has<CharacterControllerComponent>()) {
                actor.add<PawnComponent>();
                actor.get<CharacterControllerComponent>().playerControlled = false;
                actor.get<ActorComponent>().type = "Character";
                scene_->prepareRuntimeState();
            } else {
                error = std::format("o prefab \"{}\" não é um Pawn", settings.defaultPawnPrefab);
                destroy(actor);
                actor = {};
            }
        }
    } else {
        actor = spawn(settings.defaultPawn, params, &error);
        if (actor && !Pawn::from(actor)) {
            error = std::format("o tipo \"{}\" não é um Pawn", settings.defaultPawn);
            destroy(actor);
            actor = {};
        }
    }
    if (!actor) {
        log::error("GameMode: não foi possível criar o Pawn do jogador: {}", error);
        return {};
    }
    return Pawn::from(actor);
}

void GameWorld::startGameMode() {
    if (gameModeStarted_) {
        return;
    }
    gameModeStarted_ = true;
    const GameModeSettings& settings = scene_->gameMode();
    if (settings.policy == PlayerSpawnPolicy::Disabled) {
        return;
    }
    entt::registry& registry = scene_->registry();
    const std::vector<entt::entity> order = scene_->entities();

    PlayerController controller = playerController();
    Pawn pawn;
    if (controller) {
        pawn = Pawn::from(wrap(controller.get<ControllerComponent>().pawn));
        if (pawn && pawn.possessed()) {
            pawn = {};
        }
    }
    bool legacyPlayer = false;
    entt::entity start = entt::null;
    for (const entt::entity handle : order) {
        if (!pawn && settings.policy == PlayerSpawnPolicy::Auto) {
            const auto* p = registry.try_get<PawnComponent>(handle);
            if (p && p->autoPossess == AutoPossess::Player) {
                pawn = Pawn::from(wrap(handle));
            }
        }
        const auto* character = registry.try_get<CharacterControllerComponent>(handle);
        if (character && character->playerControlled && !registry.all_of<PawnComponent>(handle)) {
            legacyPlayer = true;
        }
        const auto* playerStart = registry.try_get<PlayerStartComponent>(handle);
        if (start == entt::null && playerStart && playerStart->enabled &&
            (settings.startTag.empty() || playerStart->tag == settings.startTag)) {
            start = handle;
        }
    }

    if (settings.policy == PlayerSpawnPolicy::AtPlayerStart) {
        pawn = {}; // sempre um Pawn novo no início
    }
    if (!pawn) {
        if (settings.policy == PlayerSpawnPolicy::Auto && (legacyPlayer || start == entt::null)) {
            // Personagem antigo que lê a entrada direto, ou cena sem jogador nenhum.
            if (controller && !legacyPlayer) {
                log::warn("GameMode: há um controlador do jogador, mas nenhum Pawn nem Início do jogador");
            }
            return;
        }
        SpawnParams params;
        if (settings.defaultPawnPrefab.empty()) {
            params.name = "Jogador"; // um prefab mantém o nome que tem
        }
        if (start != entt::null) {
            const glm::mat4 world = scene_->worldMatrix(start, false);
            params.position = glm::vec3(world[3]);
            params.rotation = {0.0f, 0.0f, registry.get<TransformComponent>(start).rotation.z};
        } else {
            log::warn("GameMode: nenhum Início do jogador{}; o jogador começa na origem do mundo",
                      settings.startTag.empty() ? "" : std::format(" com a marca \"{}\"", settings.startTag));
        }
        pawn = spawnDefaultPawn(params);
        if (!pawn) {
            return;
        }
    }
    if (!controller) {
        SpawnParams params;
        params.name = "Controlador do jogador";
        std::string error;
        controller = PlayerController::from(spawn(settings.playerController, params, &error));
        if (!controller) {
            if (!error.empty()) {
                log::warn("GameMode: \"{}\" não serve de controlador do jogador ({}); usando o padrão",
                          settings.playerController, error);
            }
            controller = PlayerController::from(spawn(PlayerController::kTypeName, params, &error));
        }
        if (!controller) {
            log::error("GameMode: não foi possível criar o controlador do jogador: {}", error);
            return;
        }
    }
    if (std::string why; !possess(controller, pawn, &why)) {
        log::warn("GameMode: o controlador do jogador não pôde possuir \"{}\": {}", pawn.name(), why);
    }
}

// Controladores colocados na cena com um Pawn escolhido no inspetor.
void GameWorld::possessPlacedControllers() {
    for (const entt::entity handle : std::vector<entt::entity>(scene_->entities())) {
        const Controller controller = Controller::from(wrap(handle));
        if (!controller || controller.pawn()) {
            continue;
        }
        const Pawn target = Pawn::from(wrap(controller.get<ControllerComponent>().pawn));
        if (!target || target.possessed()) {
            continue;
        }
        if (std::string why; !possess(controller, target, &why)) {
            log::warn("\"{}\" não pôde possuir \"{}\": {}", controller.name(), target.name(), why);
        }
    }
}

} // namespace izi
