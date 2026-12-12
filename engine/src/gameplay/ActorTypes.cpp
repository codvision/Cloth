#include "izi/gameplay/ActorTypes.h"

#include "izi/core/Log.h"
#include "izi/gameplay/GameMode.h"
#include "izi/scene/Scene.h"

#include <algorithm>
#include <array>
#include <format>

namespace izi {

// ---------------------------------------------------------------------------
// Nomes dos enums (arquivo e interface)
// ---------------------------------------------------------------------------
const char* pawnControllersKey(PawnControllers value) {
    switch (value) {
    case PawnControllers::Any: return "any";
    case PawnControllers::Player: return "player";
    case PawnControllers::AI: return "ai";
    }
    return "any";
}

const char* pawnControllersLabel(PawnControllers value) {
    switch (value) {
    case PawnControllers::Any: return "Qualquer";
    case PawnControllers::Player: return "Só o jogador";
    case PawnControllers::AI: return "Só IA";
    }
    return "Qualquer";
}

const char* autoPossessKey(AutoPossess value) {
    switch (value) {
    case AutoPossess::Disabled: return "disabled";
    case AutoPossess::Player: return "player";
    case AutoPossess::AI: return "ai";
    }
    return "disabled";
}

const char* autoPossessLabel(AutoPossess value) {
    switch (value) {
    case AutoPossess::Disabled: return "Não";
    case AutoPossess::Player: return "Jogador";
    case AutoPossess::AI: return "IA";
    }
    return "Não";
}

const char* controllerKindKey(ControllerKind kind) {
    return kind == ControllerKind::AI ? "ai" : "player";
}

const char* controllerKindLabel(ControllerKind kind) {
    return kind == ControllerKind::AI ? "IA" : "Jogador";
}

const char* movementModeKey(MovementMode mode) {
    switch (mode) {
    case MovementMode::Idle: return "idle";
    case MovementMode::Walking: return "walking";
    case MovementMode::Sprinting: return "sprinting";
    case MovementMode::Jumping: return "jumping";
    case MovementMode::Falling: return "falling";
    }
    return "idle";
}

const char* playerSpawnPolicyKey(PlayerSpawnPolicy policy) {
    switch (policy) {
    case PlayerSpawnPolicy::Auto: return "auto";
    case PlayerSpawnPolicy::AtPlayerStart: return "playerStart";
    case PlayerSpawnPolicy::Disabled: return "disabled";
    }
    return "auto";
}

const char* playerSpawnPolicyLabel(PlayerSpawnPolicy policy) {
    switch (policy) {
    case PlayerSpawnPolicy::Auto: return "Automático";
    case PlayerSpawnPolicy::AtPlayerStart: return "No início do jogador";
    case PlayerSpawnPolicy::Disabled: return "Desligado";
    }
    return "Automático";
}

// ---------------------------------------------------------------------------
// Registro de tipos
// ---------------------------------------------------------------------------
namespace {

constexpr std::array<std::string_view, 7> kBuiltinTypes{
    "Actor", "Pawn", "Character", "PlayerCharacter", "PlayerController", "AIController", "PlayerStart",
};

template <class T>
void ensure(const Actor& actor) {
    if (!actor.has<T>()) {
        actor.add<T>();
    }
}

} // namespace

ActorTypeRegistry::ActorTypeRegistry() {
    types_.push_back({.name = "Actor", .parent = "", .label = "Actor", .setup = {}, .behavior = {}});
    types_.push_back({.name = "Pawn",
                      .parent = "Actor",
                      .label = "Pawn",
                      .setup = [](const Actor& a, std::string&) {
                          ensure<PawnComponent>(a);
                          return true;
                      },
                      .behavior = {}});
    // Personagem físico: a cápsula fica com a origem nos pés. Sem modelo: dá para testar
    // só com colisão e movimento; o editor acrescenta um corpo visível.
    types_.push_back({.name = "Character",
                      .parent = "Pawn",
                      .label = "Personagem (Character)",
                      .setup = [](const Actor& a, std::string&) {
                          if (!a.has<CapsuleColliderComponent>()) {
                              CapsuleColliderComponent capsule;
                              capsule.offset = {0.0f, 0.0f, capsule.height * 0.5f};
                              a.add<CapsuleColliderComponent>(capsule);
                          }
                          if (!a.has<CharacterControllerComponent>()) {
                              CharacterControllerComponent controller;
                              controller.playerControlled = false; // quem manda é o Controller
                              a.add<CharacterControllerComponent>(controller);
                          } else {
                              a.get<CharacterControllerComponent>().playerControlled = false;
                          }
                          ensure<LayerComponent>(a);
                          return true;
                      },
                      .behavior = {}});
    types_.push_back({.name = "PlayerCharacter",
                      .parent = "Character",
                      .label = "Personagem do jogador",
                      .setup = [](const Actor& a, std::string&) {
                          a.get<PawnComponent>().autoPossess = AutoPossess::Player;
                          a.get<PawnComponent>().accept = PawnControllers::Any;
                          return true;
                      },
                      .behavior = {}});
    types_.push_back({.name = "PlayerController",
                      .parent = "Actor",
                      .label = "Controlador do jogador",
                      .setup = [](const Actor& a, std::string&) {
                          ControllerComponent controller;
                          controller.kind = ControllerKind::Player;
                          a.add<ControllerComponent>(controller);
                          return true;
                      },
                      .behavior = {}});
    types_.push_back({.name = "AIController",
                      .parent = "Actor",
                      .label = "Controlador de IA",
                      .setup = [](const Actor& a, std::string&) {
                          ControllerComponent controller;
                          controller.kind = ControllerKind::AI;
                          controller.followCamera = false;
                          a.add<ControllerComponent>(controller);
                          return true;
                      },
                      .behavior = {}});
    types_.push_back({.name = "PlayerStart",
                      .parent = "Actor",
                      .label = "Início do jogador",
                      .setup = [](const Actor& a, std::string&) {
                          ensure<PlayerStartComponent>(a);
                          return true;
                      },
                      .behavior = {}});
}

bool ActorTypeRegistry::isBuiltin(std::string_view name) {
    return std::find(kBuiltinTypes.begin(), kBuiltinTypes.end(), name) != kBuiltinTypes.end();
}

bool ActorTypeRegistry::add(ActorType type, std::string* error) {
    const auto failWith = [&](std::string message) {
        if (error) {
            *error = std::move(message);
        }
        return false;
    };
    if (type.name.empty()) {
        return failWith("tipo de Actor sem nome");
    }
    if (isBuiltin(type.name)) {
        return failWith(std::format("\"{}\" é um tipo embutido e não pode ser trocado", type.name));
    }
    if (type.parent.empty()) {
        type.parent = "Actor";
    }
    if (!find(type.parent)) {
        return failWith(std::format("tipo pai \"{}\" desconhecido", type.parent));
    }
    if (type.parent == type.name || derivesFrom(type.parent, type.name)) {
        return failWith(std::format("\"{}\" não pode derivar de si mesmo", type.name));
    }
    if (type.label.empty()) {
        type.label = type.name;
    }
    const auto it = std::find_if(types_.begin(), types_.end(), [&](const ActorType& t) { return t.name == type.name; });
    if (it != types_.end()) {
        *it = std::move(type);
    } else {
        types_.push_back(std::move(type));
    }
    return true;
}

const ActorType* ActorTypeRegistry::find(std::string_view name) const {
    const auto it = std::find_if(types_.begin(), types_.end(), [&](const ActorType& t) { return t.name == name; });
    return it == types_.end() ? nullptr : &*it;
}

bool ActorTypeRegistry::derivesFrom(std::string_view type, std::string_view base) const {
    std::size_t guard = 0;
    for (const ActorType* t = find(type); t && guard <= types_.size(); t = find(t->parent), ++guard) {
        if (t->name == base) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> ActorTypeRegistry::names() const {
    std::vector<std::string> out;
    out.reserve(types_.size());
    for (const ActorType& t : types_) {
        out.push_back(t.name);
    }
    return out;
}

bool ActorTypeRegistry::apply(std::string_view type, const Actor& actor, std::string& error) const {
    // Cadeia do mais básico ao próprio tipo.
    std::vector<const ActorType*> chain;
    for (const ActorType* t = find(type); t && chain.size() <= types_.size(); t = find(t->parent)) {
        chain.push_back(t);
    }
    if (chain.empty()) {
        error = std::format("tipo de Actor \"{}\" desconhecido", type);
        return false;
    }
    if (!actor.valid()) {
        error = "entidade inválida";
        return false;
    }
    ActorComponent component;
    if (const auto* existing = actor.tryGet<ActorComponent>()) {
        component = *existing;
    }
    component.type = std::string(type);
    actor.add<ActorComponent>(component);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if ((*it)->setup && !(*it)->setup(actor, error)) {
            if (error.empty()) {
                error = std::format("a montagem do tipo \"{}\" falhou", (*it)->name);
            }
            return false;
        }
    }
    return true;
}

std::unique_ptr<ActorBehavior> ActorTypeRegistry::createBehavior(std::string_view type) const {
    std::size_t guard = 0;
    for (const ActorType* t = find(type); t && guard <= types_.size(); t = find(t->parent), ++guard) {
        if (t->behavior) {
            return t->behavior();
        }
    }
    return nullptr;
}

Actor createActor(Scene& scene, std::string_view type, const SpawnParams& params, std::string* error) {
    const auto failWith = [&](std::string message) {
        if (error) {
            *error = std::move(message);
        }
        return Actor{};
    };
    const ActorTypeRegistry& types = scene.actorTypes();
    if (!types.find(type)) {
        return failWith(std::format("tipo de Actor \"{}\" desconhecido", type));
    }
    Entity parent;
    if (!params.parent.isNull()) {
        parent = scene.findById(params.parent);
        if (!parent) {
            return failWith("o pai pedido não existe na cena");
        }
    }

    Entity entity = scene.createEntity(params.name.empty() ? std::string(type) : params.name);
    auto& transform = entity.get<TransformComponent>();
    transform.position = params.position;
    transform.rotation = params.rotation;
    transform.scale = params.scale;
    const Actor actor = Actor::of(scene, entity);
    std::string reason;
    if (!types.apply(type, actor, reason)) {
        scene.destroyEntity(entity); // nada de entidade pela metade
        return failWith(std::move(reason));
    }
    if (parent && !scene.setParent(entity, parent, false)) {
        scene.destroyEntity(entity);
        return failWith("não dá para pôr este Actor como filho (ciclo, ou personagem físico com pai)");
    }
    return actor;
}

} // namespace izi
