#include "izi/gameplay/Actor.h"

#include "izi/gameplay/ActorTypes.h"
#include "izi/gameplay/GameWorld.h"
#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/Scene.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>

namespace izi {

// ---------------------------------------------------------------------------
// Actor
// ---------------------------------------------------------------------------
Actor Actor::of(Scene& scene, entt::entity handle) {
    Actor actor;
    const entt::registry& registry = scene.registry();
    if (handle == entt::null || !registry.valid(handle) || !registry.all_of<IdComponent>(handle)) {
        return actor;
    }
    actor.lifetime_ = scene.lifetime();
    actor.generation_ = scene.generation();
    actor.handle_ = handle;
    actor.id_ = registry.get<IdComponent>(handle).id;
    return actor;
}

Actor Actor::of(Scene& scene, UUID id) {
    return id.isNull() ? Actor{} : of(scene, scene.handleOf(id));
}

Actor Actor::of(Scene& scene, const Entity& entity) {
    return of(scene, entity.handle());
}

Scene* Actor::scene() const {
    const std::shared_ptr<const SceneLifetime> lifetime = lifetime_.lock();
    if (!lifetime || lifetime->generation != generation_) {
        return nullptr;
    }
    return lifetime->scene;
}

entt::registry* Actor::registryOrNull() const {
    Scene* owner = scene();
    if (!owner) {
        return nullptr;
    }
    entt::registry& registry = owner->registry();
    if (handle_ == entt::null || !registry.valid(handle_)) {
        return nullptr;
    }
    // A versão do handle do EnTT já separa entidades recicladas; o UUID confere de novo.
    const auto* id = registry.try_get<IdComponent>(handle_);
    return id && id->id == id_ ? &registry : nullptr;
}

bool Actor::valid() const {
    return registryOrNull() != nullptr;
}

bool Actor::pendingDestroy() const {
    return has<PendingDestroyComponent>();
}

bool Actor::hasBegunPlay() const {
    const auto* state = tryGet<ActorStateComponent>();
    return state && state->begun;
}

entt::entity Actor::handle() const {
    return valid() ? handle_ : entt::null;
}

Entity Actor::entity() const {
    entt::registry* registry = registryOrNull();
    return registry ? Entity{handle_, registry} : Entity{};
}

GameWorld* Actor::world() const {
    Scene* owner = valid() ? scene() : nullptr;
    return owner ? owner->world() : nullptr;
}

std::string Actor::typeName() const {
    if (const auto* actor = tryGet<ActorComponent>()) {
        return actor->type;
    }
    return std::string(kTypeName);
}

bool Actor::isA(std::string_view type) const {
    if (!valid()) {
        return false;
    }
    // Os embutidos são definidos pelos componentes: um Character de outro tipo registrado
    // (ou montado à mão) continua sendo Character.
    if (type == Actor::kTypeName) {
        return true;
    }
    if (type == Pawn::kTypeName) {
        return Pawn::from(*this).valid();
    }
    if (type == Character::kTypeName) {
        return Character::from(*this).valid();
    }
    if (type == PlayerCharacter::kTypeName) {
        return PlayerCharacter::from(*this).valid();
    }
    if (type == Controller::kTypeName) {
        return Controller::from(*this).valid();
    }
    if (type == PlayerController::kTypeName) {
        return PlayerController::from(*this).valid();
    }
    if (type == AIController::kTypeName) {
        return AIController::from(*this).valid();
    }
    if (type == "PlayerStart") {
        return has<PlayerStartComponent>();
    }
    const auto* actor = tryGet<ActorComponent>();
    return actor && scene()->actorTypes().derivesFrom(actor->type, type);
}

std::string Actor::name() const {
    const auto* name = tryGet<NameComponent>();
    return name ? name->name : std::string();
}

void Actor::setName(std::string name) const {
    if (auto* component = tryGet<NameComponent>()) {
        component->name = std::move(name);
    }
}

TransformComponent* Actor::transform() const {
    return tryGet<TransformComponent>();
}

glm::vec3 Actor::position() const {
    const TransformComponent* t = transform();
    return t ? t->position : glm::vec3(0.0f);
}

void Actor::setPosition(const glm::vec3& position) const {
    if (TransformComponent* t = transform()) {
        t->position = position;
    }
}

glm::vec3 Actor::rotation() const {
    const TransformComponent* t = transform();
    return t ? t->rotation : glm::vec3(0.0f);
}

void Actor::setRotation(const glm::vec3& degrees) const {
    if (TransformComponent* t = transform()) {
        t->rotation = degrees;
    }
}

glm::vec3 Actor::scale() const {
    const TransformComponent* t = transform();
    return t ? t->scale : glm::vec3(1.0f);
}

void Actor::setScale(const glm::vec3& scale) const {
    if (TransformComponent* t = transform()) {
        t->scale = scale;
    }
}

glm::vec3 Actor::worldPosition() const {
    return valid() ? scene()->worldPosition(handle_) : glm::vec3(0.0f);
}

Actor Actor::parent() const {
    if (!valid()) {
        return {};
    }
    Scene& owner = *scene();
    return of(owner, owner.parentOf(handle_));
}

std::vector<Actor> Actor::children() const {
    std::vector<Actor> out;
    if (!valid()) {
        return out;
    }
    Scene& owner = *scene();
    for (const entt::entity child : owner.childrenOf(handle_)) {
        out.push_back(of(owner, child));
    }
    return out;
}

bool Actor::attachTo(const Actor& parent, bool keepWorldTransform) const {
    if (!valid() || !parent.valid() || parent.scene() != scene()) {
        return false;
    }
    return scene()->setParent(entity(), parent.entity(), keepWorldTransform);
}

bool Actor::detach(bool keepWorldTransform) const {
    return valid() && scene()->setParent(entity(), Entity{}, keepWorldTransform);
}

bool Actor::operator==(const Actor& other) const {
    const bool sameLifetime = !lifetime_.owner_before(other.lifetime_) && !other.lifetime_.owner_before(lifetime_);
    return sameLifetime && generation_ == other.generation_ && handle_ == other.handle_ && id_ == other.id_;
}

// ---------------------------------------------------------------------------
// Pawn / Character / PlayerCharacter
// ---------------------------------------------------------------------------
Pawn Pawn::from(const Actor& actor) {
    const Pawn pawn(actor);
    return pawn.valid() ? pawn : Pawn{};
}

Controller Pawn::controller() const {
    const auto* state = tryGet<PawnStateComponent>();
    if (!state || state->controller.isNull()) {
        return {};
    }
    return Controller::from(Actor::of(*scene(), state->controller));
}

bool Pawn::possessed() const {
    return controller().valid();
}

PawnCommand Pawn::command() const {
    const auto* state = tryGet<PawnStateComponent>();
    return state ? state->command : PawnCommand{};
}

Character Character::from(const Actor& actor) {
    const Character character(actor);
    return character.valid() ? character : Character{};
}

glm::vec3 Character::velocity() const {
    const CharacterStateComponent* s = state();
    return s ? s->velocity : glm::vec3(0.0f);
}

bool Character::grounded() const {
    const CharacterStateComponent* s = state();
    return s && s->grounded;
}

MovementMode Character::mode() const {
    const CharacterStateComponent* s = state();
    return s ? s->mode : MovementMode::Idle;
}

glm::vec2 Character::desiredDirection() const {
    const CharacterStateComponent* s = state();
    return s ? s->desiredDirection : glm::vec2(0.0f);
}

void Character::launch(float upSpeed) const {
    auto* s = tryGet<CharacterStateComponent>();
    if (!s || !std::isfinite(upSpeed)) {
        return;
    }
    s->velocity.z = std::clamp(upSpeed, -1.0e4f, 1.0e4f);
    s->launchPending = upSpeed > 0.0f; // sai do chão mesmo apoiado (como e:setVelocity nos scripts)
}

float Character::capsuleRadius() const {
    const glm::vec3 s = glm::abs(scale());
    const auto* capsule = tryGet<CapsuleColliderComponent>();
    return (capsule ? std::abs(capsule->radius) : CharacterCapsule{}.radius) * std::max(s.x, s.y);
}

float Character::capsuleHeight() const {
    const auto* capsule = tryGet<CapsuleColliderComponent>();
    return (capsule ? std::abs(capsule->height) : CharacterCapsule{}.height) * std::abs(scale().z);
}

PlayerCharacter PlayerCharacter::from(const Actor& actor) {
    const PlayerCharacter character(actor);
    return character.valid() ? character : PlayerCharacter{};
}

bool PlayerCharacter::valid() const {
    if (!Character::valid()) {
        return false;
    }
    if (get<PawnComponent>().autoPossess == AutoPossess::Player) {
        return true;
    }
    const Controller owner = controller();
    return owner.valid() && owner.kind() == ControllerKind::Player;
}

// ---------------------------------------------------------------------------
// Controllers
// ---------------------------------------------------------------------------
Controller Controller::from(const Actor& actor) {
    const Controller controller(actor);
    return controller.valid() ? controller : Controller{};
}

ControllerKind Controller::kind() const {
    const auto* c = tryGet<ControllerComponent>();
    return c ? c->kind : ControllerKind::Player;
}

Pawn Controller::pawn() const {
    const auto* state = tryGet<ControllerStateComponent>();
    if (!state || state->pawn.isNull()) {
        return {};
    }
    return Pawn::from(Actor::of(*scene(), state->pawn));
}

bool Controller::possess(const Pawn& pawn, std::string* why) const {
    GameWorld* w = world();
    if (!w) {
        if (why) {
            *why = "a posse só existe durante o jogo";
        }
        return false;
    }
    return w->possess(*this, pawn, why);
}

void Controller::unpossess() const {
    if (GameWorld* w = world()) {
        w->unpossess(*this);
    }
}

PlayerController PlayerController::from(const Actor& actor) {
    const PlayerController controller(actor);
    return controller.valid() ? controller : PlayerController{};
}

AIController AIController::from(const Actor& actor) {
    const AIController controller(actor);
    return controller.valid() ? controller : AIController{};
}

ControllerStateComponent* AIController::aiState() const {
    return valid() ? tryGet<ControllerStateComponent>() : nullptr;
}

void AIController::setMove(const glm::vec2& direction) const {
    if (ControllerStateComponent* s = aiState()) {
        glm::vec2 move = glm::clamp(direction, glm::vec2(-1.0f), glm::vec2(1.0f));
        if (!std::isfinite(move.x) || !std::isfinite(move.y)) {
            move = glm::vec2(0.0f);
        }
        s->aiCommand.move = move;
        s->aiCommand.cameraRelative = false;
        s->hasMoveTarget = false;
        s->moveStatus = glm::dot(move, move) > 1e-6f ? MoveStatus::Moving : MoveStatus::Idle;
    }
}

void AIController::setSprint(bool sprint) const {
    if (ControllerStateComponent* s = aiState()) {
        s->aiCommand.sprint = sprint;
    }
}

void AIController::jump() const {
    if (ControllerStateComponent* s = aiState()) {
        s->jumpRequested = true;
    }
}

void AIController::moveTo(const glm::vec3& target, float acceptRadius) const {
    ControllerStateComponent* s = aiState();
    if (!s || !std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z)) {
        return;
    }
    s->hasMoveTarget = true;
    s->moveTarget = target;
    s->acceptRadius = std::isfinite(acceptRadius) ? std::clamp(acceptRadius, 0.05f, 1000.0f) : 0.5f;
    s->moveStatus = MoveStatus::Moving;
}

void AIController::stop() const {
    if (ControllerStateComponent* s = aiState()) {
        s->aiCommand.move = glm::vec2(0.0f);
        s->aiCommand.sprint = false;
        s->hasMoveTarget = false;
        s->moveStatus = MoveStatus::Idle;
    }
}

MoveStatus AIController::moveStatus() const {
    const ControllerStateComponent* s = aiState();
    return s ? s->moveStatus : MoveStatus::Idle;
}

} // namespace izi
