// API da engine para os scripts Lua. Referência para quem escreve scripts: docs/SCRIPTS.md.
//
// Convenções:
//   - vetores entram e saem como números soltos: local x, y, z = e:position()
//   - ângulos em graus; distâncias em metros; tempo em segundos
//   - entidades são objetos com métodos (e:name()); uma entidade excluída dá erro ao ser
//     usada, exceto em e:valid()

#include "ScriptInternal.h"

#include "izi/core/Log.h"
#include "izi/gameplay/Actor.h"
#include "izi/gameplay/GameWorld.h"
#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/InputMap.h"
#include "izi/scene/Scene.h"
#include "izi/scene/SceneSerializer.h"

#include <glm/common.hpp>

#include <algorithm>
#include <optional>
#include <utility>
#include <cmath>
#include <string>
#include <string_view>

namespace izi::script {

namespace {

constexpr const char* kEntityMeta = "izi.Entity";
constexpr const char* kEntityCache = "izi.entities"; // tabela fraca id -> userdata

struct LuaEntity {
    std::uint64_t id;
};

float toFloat(lua_Number value) {
    return static_cast<float>(value);
}

float checkFloat(lua_State* L, int index) {
    return toFloat(luaL_checknumber(L, index));
}

float optFloat(lua_State* L, int index, float fallback) {
    return toFloat(luaL_optnumber(L, index, static_cast<lua_Number>(fallback)));
}

UUID checkEntityId(lua_State* L, int index) {
    const auto* entity = static_cast<const LuaEntity*>(luaL_checkudata(L, index, kEntityMeta));
    return UUID(entity->id);
}

Entity checkEntity(lua_State* L, int index) {
    const UUID id = checkEntityId(L, index);
    Entity entity = requireScene(L).findById(id);
    if (!entity) {
        luaL_error(L, "a entidade não existe mais (use e:valid() para conferir)");
    }
    return entity;
}

void pushVec3(lua_State* L, const glm::vec3& v) {
    lua_pushnumber(L, v.x);
    lua_pushnumber(L, v.y);
    lua_pushnumber(L, v.z);
}

void pushEntityOrNil(lua_State* L, Entity entity) {
    if (entity) {
        pushEntity(L, entity.id());
    } else {
        lua_pushnil(L);
    }
}

// ---- Entidade -------------------------------------------------------------
int entityId(lua_State* L) {
    lua_pushstring(L, checkEntityId(L, 1).toString().c_str());
    return 1;
}

int entityValid(lua_State* L) {
    const UUID id = checkEntityId(L, 1);
    State& state = State::from(L);
    lua_pushboolean(L, state.scene && state.scene->findById(id));
    return 1;
}

int entityName(lua_State* L) {
    lua_pushstring(L, checkEntity(L, 1).name().c_str());
    return 1;
}

int entitySetName(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    entity.get<NameComponent>().name = luaL_checkstring(L, 2);
    return 0;
}

int entityPosition(lua_State* L) {
    pushVec3(L, checkEntity(L, 1).get<TransformComponent>().position);
    return 3;
}

int entityWorldPosition(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const glm::mat4 world = requireScene(L).worldMatrix(entity.handle(), false);
    pushVec3(L, glm::vec3(world[3]));
    return 3;
}

int entitySetPosition(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    auto& position = entity.get<TransformComponent>().position;
    position.x = checkFloat(L, 2);
    position.y = checkFloat(L, 3);
    position.z = optFloat(L, 4, position.z);
    return 0;
}

int entityMove(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    auto& position = entity.get<TransformComponent>().position;
    position.x += checkFloat(L, 2);
    position.y += optFloat(L, 3, 0.0f);
    position.z += optFloat(L, 4, 0.0f);
    return 0;
}

int entityRotation(lua_State* L) {
    pushVec3(L, checkEntity(L, 1).get<TransformComponent>().rotation);
    return 3;
}

// e:setRotation(z) gira em torno do eixo vertical; e:setRotation(x, y, z) define os três ângulos.
int entitySetRotation(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    auto& rotation = entity.get<TransformComponent>().rotation;
    if (lua_gettop(L) <= 2) {
        rotation.z = checkFloat(L, 2);
    } else {
        rotation = {checkFloat(L, 2), checkFloat(L, 3), checkFloat(L, 4)};
    }
    return 0;
}

int entityScale(lua_State* L) {
    pushVec3(L, checkEntity(L, 1).get<TransformComponent>().scale);
    return 3;
}

// e:setScale(s) escala igual nos três eixos; e:setScale(x, y, z) por eixo.
int entitySetScale(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    auto& scale = entity.get<TransformComponent>().scale;
    if (lua_gettop(L) <= 2) {
        scale = glm::vec3(checkFloat(L, 2));
    } else {
        scale = {checkFloat(L, 2), checkFloat(L, 3), optFloat(L, 4, scale.z)};
    }
    return 0;
}

std::optional<glm::vec3> currentVelocity(lua_State* L, const Entity& entity) {
    if (const auto* character = entity.tryGet<CharacterStateComponent>()) {
        return character->velocity;
    }
    if (const PhysicsWorld* physics = requireScene(L).physics()) {
        return physics->velocity(entity.handle());
    }
    return std::nullopt;
}

int entityVelocity(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    pushVec3(L, currentVelocity(L, entity).value_or(glm::vec3(0.0f)));
    return 3;
}

// e:setVelocity(x, y [, z]): sem z, mantém a velocidade vertical atual.
int entitySetVelocity(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    const glm::vec3 current = currentVelocity(L, entity).value_or(glm::vec3(0.0f));
    const glm::vec3 velocity{checkFloat(L, 2), checkFloat(L, 3), optFloat(L, 4, current.z)};
    if (auto* character = entity.tryGet<CharacterStateComponent>()) {
        character->velocity = velocity;
        if (velocity.z > 0.0f) {
            character->launchPending = true; // sai do chão mesmo apoiado (trampolim)
        }
    } else if (PhysicsWorld* physics = requireScene(L).physics()) {
        physics->setVelocity(entity.handle(), velocity);
    }
    return 0;
}

// e:applyImpulse(x, y, z) em N·s.
int entityApplyImpulse(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    const glm::vec3 impulse{checkFloat(L, 2), checkFloat(L, 3), optFloat(L, 4, 0.0f)};
    if (auto* character = entity.tryGet<CharacterStateComponent>()) {
        const auto* controller = entity.tryGet<CharacterControllerComponent>();
        const float mass = controller ? std::max(controller->mass, 1.0f) : 70.0f;
        character->velocity += impulse / mass;
        if (impulse.z > 0.0f) {
            character->launchPending = true;
        }
    } else if (PhysicsWorld* physics = requireScene(L).physics()) {
        physics->applyImpulse(entity.handle(), impulse);
    }
    return 0;
}

// Juntas: ângulo (graus), força (N), quebra e motor. Sem junta: 0, false, nada acontece.
int entityJointAngle(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const auto* state = entity.tryGet<JointStateComponent>();
    lua_pushnumber(L, state ? state->angle : 0.0);
    return 1;
}

int entityJointForce(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const auto* state = entity.tryGet<JointStateComponent>();
    lua_pushnumber(L, state && state->active ? state->force : 0.0);
    return 1;
}

int entityJointBroken(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const auto* state = entity.tryGet<JointStateComponent>();
    lua_pushboolean(L, state && state->broken);
    return 1;
}

// e:breakJoint(): solta a junta no próximo passo (onJointBreak é chamado como se arrebentasse).
int entityBreakJoint(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* state = entity.tryGet<JointStateComponent>()) {
        state->broken = true;
    }
    return 0;
}

// e:setMotor(velocidade [, força]): graus por segundo e N·m. Sem força, usa a do inspetor
// (ou 1000 N·m se a junta estava sem motor). setMotor(0, 0) desliga.
int entitySetMotor(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* joint = entity.tryGet<JointComponent>()) {
        joint->motorSpeed = checkFloat(L, 2);
        if (!lua_isnoneornil(L, 3)) {
            joint->motorTorque = std::max(checkFloat(L, 3), 0.0f);
        } else if (joint->motorTorque <= 0.0f) {
            joint->motorTorque = 1000.0f;
        }
    }
    return 0;
}

int entityGrounded(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const auto* character = entity.tryGet<CharacterStateComponent>();
    lua_pushboolean(L, character && character->grounded);
    return 1;
}

int entityParent(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    Scene& scene = requireScene(L);
    const entt::entity parent = scene.parentOf(entity.handle());
    pushEntityOrNil(L, parent == entt::null ? Entity{} : scene.wrap(parent));
    return 1;
}

int entityChildren(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    Scene& scene = requireScene(L);
    const auto children = scene.childrenOf(entity.handle());
    lua_createtable(L, static_cast<int>(children.size()), 0);
    int index = 1;
    for (const entt::entity child : children) {
        pushEntity(L, scene.wrap(child).id());
        lua_rawseti(L, -2, index++);
    }
    return 1;
}

Entity findDescendant(Scene& scene, entt::entity handle, std::string_view name) {
    for (const entt::entity child : scene.childrenOf(handle)) {
        Entity entity = scene.wrap(child);
        if (entity.name() == name) {
            return entity;
        }
        if (Entity found = findDescendant(scene, child, name)) {
            return found;
        }
    }
    return {};
}

int entityChild(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    pushEntityOrNil(L, findDescendant(requireScene(L), entity.handle(), luaL_checkstring(L, 2)));
    return 1;
}

int entityDestroy(lua_State* L) {
    const UUID id = checkEntityId(L, 1);
    State::from(L).destroyQueue.push_back(id); // no fim do passo: o script atual termina antes
    return 0;
}

// Instância do script da entidade (para chamar funções de outro script).
int entityScript(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    State& state = State::from(L);
    const auto it = state.instances.find(entity.handle());
    if (it == state.instances.end() || it->second.self == LUA_NOREF) {
        lua_pushnil(L);
    } else {
        lua_rawgeti(L, LUA_REGISTRYINDEX, it->second.self);
    }
    return 1;
}

// ---- Toques e gatilhos ------------------------------------------------------
// Entidades encostadas nesta (as mesmas de onTouch, até o onTouchEnd).
int entityTouching(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    State& state = State::from(L);
    Scene& scene = requireScene(L);
    const std::uint64_t self = entity.id().value();
    lua_newtable(L);
    lua_Integer index = 0;
    for (const auto& [pair, missing] : state.touching) {
        if (pair.first != self && pair.second != self) {
            continue;
        }
        const UUID other(pair.first == self ? pair.second : pair.first);
        if (scene.findById(other)) {
            pushEntity(L, other);
            lua_rawseti(L, -2, ++index);
        }
    }
    return 1;
}

int entityIsTouching(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const UUID other = checkEntityId(L, 2);
    const std::uint64_t a = entity.id().value();
    const std::uint64_t b = other.value();
    const auto& touching = State::from(L).touching;
    lua_pushboolean(L, touching.contains(a < b ? std::pair{a, b} : std::pair{b, a}));
    return 1;
}

// Quem está dentro do gatilho agora (lista vazia se a entidade não é um gatilho).
int entityInside(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    Scene& scene = requireScene(L);
    lua_newtable(L);
    if (const auto* trigger = entity.tryGet<TriggerStateComponent>()) {
        lua_Integer index = 0;
        for (const UUID other : trigger->inside) {
            if (scene.findById(other)) {
                pushEntity(L, other);
                lua_rawseti(L, -2, ++index);
            }
        }
    }
    return 1;
}

// e:has("pointLight"): mesmo nome usado no arquivo de cena.
template <class... C>
bool hasComponentByKey(const Entity& entity, std::string_view key, TypeList<C...>) {
    bool found = false;
    ((found = found || (key == C::kKey && entity.has<C>())), ...);
    return found;
}

int entityHas(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    lua_pushboolean(L, hasComponentByKey(entity, luaL_checkstring(L, 2), SerializableComponents{}));
    return 1;
}

int entityColor(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const auto* renderer = entity.tryGet<MeshRendererComponent>();
    const glm::vec4 color = renderer ? renderer->color : glm::vec4(1.0f);
    for (int i = 0; i < 4; ++i) {
        lua_pushnumber(L, color[i]);
    }
    return 4;
}

int entitySetColor(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* renderer = entity.tryGet<MeshRendererComponent>()) {
        renderer->color = {checkFloat(L, 2), checkFloat(L, 3), checkFloat(L, 4), optFloat(L, 5, renderer->color.a)};
    }
    return 0;
}

int entitySetEmissive(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* renderer = entity.tryGet<MeshRendererComponent>()) {
        renderer->emissiveIntensity = std::max(checkFloat(L, 2), 0.0f);
    }
    return 0;
}

int entitySetLight(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* light = entity.tryGet<PointLightComponent>()) {
        light->intensity = std::max(checkFloat(L, 2), 0.0f);
        light->range = std::max(optFloat(L, 3, light->range), 0.01f);
    }
    if (auto* spot = entity.tryGet<SpotLightComponent>()) {
        spot->intensity = std::max(checkFloat(L, 2), 0.0f);
        spot->range = std::max(optFloat(L, 3, spot->range), 0.01f);
    }
    return 0;
}

int entityLight(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    if (const auto* spot = entity.tryGet<SpotLightComponent>(); spot && !entity.has<PointLightComponent>()) {
        lua_pushnumber(L, spot->intensity);
        lua_pushnumber(L, spot->range);
        return 2;
    }
    const auto* light = entity.tryGet<PointLightComponent>();
    lua_pushnumber(L, light ? light->intensity : 0.0f);
    lua_pushnumber(L, light ? light->range : 0.0f);
    return 2;
}

// e:setSpot(abertura [, centroCheio]) em graus.
int entitySetSpot(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* spot = entity.tryGet<SpotLightComponent>()) {
        spot->outerAngle = checkFloat(L, 2);
        spot->innerAngle = optFloat(L, 3, std::min(spot->innerAngle, spot->outerAngle - 0.5f));
        clampSpotAngles(spot->innerAngle, spot->outerAngle);
    }
    return 0;
}

int entityEmissive(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    const auto* renderer = entity.tryGet<MeshRendererComponent>();
    lua_pushnumber(L, renderer ? renderer->emissiveIntensity : 0.0f);
    return 1;
}

int entitySetVisible(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* renderer = entity.tryGet<MeshRendererComponent>()) {
        renderer->visible = lua_toboolean(L, 2) != 0;
    }
    return 0;
}

int entityPlaySound(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* state = entity.tryGet<AudioSourceStateComponent>()) {
        ++state->playRequests;
    }
    return 0;
}

int entityStopSound(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* state = entity.tryGet<AudioSourceStateComponent>()) {
        ++state->stopRequests;
    }
    return 0;
}

// e:playAnimation("abrir" [, loop]): toca um clipe fixo (deixa de seguir o personagem e
// desliga a máquina de estados). Com máquina de estados e um estado com esse nome, vai
// para o estado.
int entityPlayAnimation(lua_State* L) {
    Entity entity = checkEntity(L, 1);
    if (auto* animator = entity.tryGet<AnimatorComponent>()) {
        const char* name = luaL_checkstring(L, 2);
        if (animator->graph.enabled && animator->graph.findState(name)) {
            if (auto* state = entity.tryGet<AnimatorStateComponent>()) {
                state->forcedNode = name;
            }
            return 0;
        }
        animator->graph.enabled = false;
        animator->followCharacter = false;
        animator->clip = luaL_checkstring(L, 2);
        if (!lua_isnoneornil(L, 3)) {
            animator->loop = lua_toboolean(L, 3) != 0;
        }
    }
    return 0;
}

// Animador desta entidade ou, sem um, do primeiro descendente que tiver (o modelo costuma
// ser filho do personagem).
Entity findAnimator(Scene& scene, Entity entity) {
    if (!entity || entity.has<AnimatorStateComponent>()) {
        return entity;
    }
    for (const entt::entity child : scene.childrenOf(entity.handle())) {
        if (Entity found = findAnimator(scene, scene.wrap(child)); found && found.has<AnimatorStateComponent>()) {
            return found;
        }
    }
    return {};
}

AnimatorStateComponent* animatorState(lua_State* L, int index) {
    Entity entity = findAnimator(requireScene(L), checkEntity(L, index));
    return entity ? entity.tryGet<AnimatorStateComponent>() : nullptr;
}

// e:setAnimParam("velocidade", 2) ou ("armado", true)
int entitySetAnimParam(lua_State* L) {
    AnimatorStateComponent* state = animatorState(L, 1);
    const char* name = luaL_checkstring(L, 2);
    const float value = lua_isboolean(L, 3) ? (lua_toboolean(L, 3) ? 1.0f : 0.0f) : checkFloat(L, 3);
    if (state) {
        state->params[name] = value;
    }
    return 0;
}

// e:triggerAnim("atacar"): liga um gatilho; a transição que o usar o desliga.
int entityTriggerAnim(lua_State* L) {
    AnimatorStateComponent* state = animatorState(L, 1);
    const char* name = luaL_checkstring(L, 2);
    if (state) {
        state->params[name] = 1.0f;
    }
    return 0;
}

int entityAnimParam(lua_State* L) {
    const AnimatorStateComponent* state = animatorState(L, 1);
    const char* name = luaL_checkstring(L, 2);
    double value = 0.0;
    if (state) {
        if (const auto it = state->params.find(name); it != state->params.end()) {
            value = it->second;
        }
    }
    lua_pushnumber(L, value);
    return 1;
}

// Estado atual da máquina de estados (sem ela, o clipe que está tocando).
int entityAnimState(lua_State* L) {
    const AnimatorStateComponent* state = animatorState(L, 1);
    if (!state) {
        lua_pushnil(L);
    } else {
        const std::string& name = state->node.empty() ? state->clip : state->node;
        lua_pushlstring(L, name.data(), name.size());
    }
    return 1;
}

// e:setAnimState("Morrendo"): pula para o estado (com a mistura padrão do animador).
int entitySetAnimState(lua_State* L) {
    AnimatorStateComponent* state = animatorState(L, 1);
    const char* name = luaL_checkstring(L, 2);
    if (state) {
        state->forcedNode = name;
    }
    return 0;
}

int entityEquals(lua_State* L) {
    const auto* a = static_cast<const LuaEntity*>(luaL_testudata(L, 1, kEntityMeta));
    const auto* b = static_cast<const LuaEntity*>(luaL_testudata(L, 2, kEntityMeta));
    lua_pushboolean(L, a && b && a->id == b->id);
    return 1;
}

int entityToString(lua_State* L) {
    const UUID id = checkEntityId(L, 1);
    State& state = State::from(L);
    const Entity entity = state.scene ? state.scene->findById(id) : Entity{};
    if (entity) {
        lua_pushfstring(L, "Entidade(%s)", entity.name().c_str());
    } else {
        lua_pushfstring(L, "Entidade(%s, excluída)", id.toString().c_str());
    }
    return 1;
}

// ---- scene ------------------------------------------------------------------
int sceneFind(lua_State* L) {
    pushEntityOrNil(L, requireScene(L).findByName(luaL_checkstring(L, 1)));
    return 1;
}

int sceneFindById(lua_State* L) {
    const auto id = UUID::parse(luaL_checkstring(L, 1));
    pushEntityOrNil(L, id ? requireScene(L).findById(*id) : Entity{});
    return 1;
}

// ---- Gameplay framework (Actor, Pawn, Controller) ---------------------------
Actor actorAt(lua_State* L, int index) {
    return Actor::of(requireScene(L), checkEntity(L, index));
}

void pushActorOrNil(lua_State* L, const Actor& actor) {
    if (actor.valid()) {
        pushEntity(L, actor.id());
    } else {
        lua_pushnil(L);
    }
}

AIController checkAI(lua_State* L, const char* method) {
    const AIController ai = AIController::from(actorAt(L, 1));
    if (!ai) {
        luaL_error(L, "%s: a entidade não é um controlador de IA", method);
    }
    return ai;
}

// e:actorType() -> "PlayerCharacter", ou nil se a entidade não tiver o componente Actor.
int entityActorType(lua_State* L) {
    const Actor actor = actorAt(L, 1);
    if (const auto* component = actor.tryGet<ActorComponent>()) {
        lua_pushstring(L, component->type.c_str());
    } else {
        lua_pushnil(L);
    }
    return 1;
}

// e:isA("Pawn") / e:isA("Character") / e:isA("MeuTipo")
int entityIsA(lua_State* L) {
    lua_pushboolean(L, actorAt(L, 1).isA(luaL_checkstring(L, 2)));
    return 1;
}

// pawn:controller() -> quem possui (ou nil)
int entityController(lua_State* L) {
    pushActorOrNil(L, Pawn::from(actorAt(L, 1)).controller());
    return 1;
}

// controller:pawn() -> Pawn possuído (ou nil)
int entityPawn(lua_State* L) {
    pushActorOrNil(L, Controller::from(actorAt(L, 1)).pawn());
    return 1;
}

// controller:possess(pawn) -> true, ou false e o motivo
int entityPossess(lua_State* L) {
    const Controller controller = Controller::from(actorAt(L, 1));
    if (!controller) {
        return luaL_error(L, "possess: a entidade não é um controlador");
    }
    const Pawn pawn = Pawn::from(actorAt(L, 2));
    std::string why = "o alvo não é um Pawn";
    const bool ok = pawn && controller.possess(pawn, &why);
    lua_pushboolean(L, ok);
    if (ok) {
        return 1;
    }
    lua_pushstring(L, why.c_str());
    return 2;
}

int entityUnpossess(lua_State* L) {
    const Controller controller = Controller::from(actorAt(L, 1));
    if (!controller) {
        return luaL_error(L, "unpossess: a entidade não é um controlador");
    }
    controller.unpossess();
    return 0;
}

// ia:moveTo(x, y [, raio]): anda em linha reta até o ponto (sem desviar de nada).
int entityMoveTo(lua_State* L) {
    const AIController ai = checkAI(L, "moveTo");
    ai.moveTo({checkFloat(L, 2), checkFloat(L, 3), 0.0f}, optFloat(L, 4, 0.5f));
    return 0;
}

// ia:setMove(x, y): direção no mundo (-1..1) até mudar ou stopMove().
int entitySetMove(lua_State* L) {
    checkAI(L, "setMove").setMove({checkFloat(L, 2), checkFloat(L, 3)});
    return 0;
}

int entityStopMove(lua_State* L) {
    checkAI(L, "stopMove").stop();
    return 0;
}

int entityJump(lua_State* L) {
    checkAI(L, "jump").jump();
    return 0;
}

int entitySetSprint(lua_State* L) {
    checkAI(L, "setSprint").setSprint(lua_toboolean(L, 2) != 0);
    return 0;
}

// ia:moveStatus() -> "idle", "moving" ou "arrived"
int entityMoveStatus(lua_State* L) {
    const MoveStatus status = checkAI(L, "moveStatus").moveStatus();
    lua_pushstring(L, status == MoveStatus::Moving ? "moving" : status == MoveStatus::Arrived ? "arrived" : "idle");
    return 1;
}

// personagem:movementMode() -> "idle", "walking", "sprinting", "jumping", "falling" (ou nil)
int entityMovementMode(lua_State* L) {
    const Entity entity = checkEntity(L, 1);
    if (const auto* state = entity.tryGet<CharacterStateComponent>()) {
        lua_pushstring(L, movementModeKey(state->mode));
    } else {
        lua_pushnil(L);
    }
    return 1;
}

// pawn:command() -> {moveX, moveY, jump, jumpHeld, sprint, interact, interactHeld} (ou nil)
int entityCommand(lua_State* L) {
    const Pawn pawn = Pawn::from(actorAt(L, 1));
    if (!pawn) {
        lua_pushnil(L);
        return 1;
    }
    const PawnCommand command = pawn.command();
    lua_createtable(L, 0, 7);
    lua_pushnumber(L, command.move.x);
    lua_setfield(L, -2, "moveX");
    lua_pushnumber(L, command.move.y);
    lua_setfield(L, -2, "moveY");
    lua_pushboolean(L, command.jumpPressed);
    lua_setfield(L, -2, "jump");
    lua_pushboolean(L, command.jumpHeld);
    lua_setfield(L, -2, "jumpHeld");
    lua_pushboolean(L, command.sprint);
    lua_setfield(L, -2, "sprint");
    lua_pushboolean(L, command.interactPressed);
    lua_setfield(L, -2, "interact");
    lua_pushboolean(L, command.interactHeld);
    lua_setfield(L, -2, "interactHeld");
    return 1;
}

// scene.spawn("Tipo" [, x, y, z]): cria um Actor de um tipo registrado (onSpawn e beginPlay na hora).
int sceneSpawn(lua_State* L) {
    const std::string type = luaL_checkstring(L, 1);
    Scene& scene = requireScene(L);
    GameWorld* world = scene.world();
    if (!world) {
        return luaL_error(L, "scene.spawn: só durante o jogo");
    }
    SpawnParams params;
    params.position = {optFloat(L, 2, 0.0f), optFloat(L, 3, 0.0f), optFloat(L, 4, 0.0f)};
    std::string error;
    const Actor actor = world->spawn(type, params, &error);
    if (!actor) {
        return luaL_error(L, "scene.spawn(\"%s\"): %s", type.c_str(), error.c_str());
    }
    pushEntity(L, actor.id());
    return 1;
}

// scene.player() -> o Pawn do jogador (ou nil); scene.playerController() -> o controlador.
int scenePlayer(lua_State* L) {
    const GameWorld* world = requireScene(L).world();
    pushActorOrNil(L, world ? Actor(world->playerPawn()) : Actor{});
    return 1;
}

int scenePlayerController(lua_State* L) {
    const GameWorld* world = requireScene(L).world();
    pushActorOrNil(L, world ? Actor(world->playerController()) : Actor{});
    return 1;
}

int sceneCreate(lua_State* L) {
    Scene& scene = requireScene(L);
    Entity entity = scene.createEntity(luaL_optstring(L, 1, "Entidade"));
    auto& position = entity.get<TransformComponent>().position;
    position = {optFloat(L, 2, 0.0f), optFloat(L, 3, 0.0f), optFloat(L, 4, 0.0f)};
    pushEntity(L, entity.id());
    return 1;
}

// scene.instantiate("prefabs/caixa.izprefab", x, y [, z]): devolve a raiz criada.
int sceneInstantiate(lua_State* L) {
    const std::string path = luaL_checkstring(L, 1);
    Scene& scene = requireScene(L);
    State& state = State::from(L);
    const std::optional<std::string> text = state.loader.load(path);
    if (!text) {
        return luaL_error(L, "prefab não encontrado: %s", path.c_str());
    }
    std::string error;
    const std::vector<Entity> roots = SceneSerializer::instantiatePrefab(scene, *text, path, &error);
    if (roots.empty()) {
        return luaL_error(L, "prefab inválido (%s): %s", path.c_str(), error.c_str());
    }
    Entity root = roots.front();
    if (!lua_isnoneornil(L, 2)) {
        auto& position = root.get<TransformComponent>().position;
        position.x = checkFloat(L, 2);
        position.y = checkFloat(L, 3);
        position.z = optFloat(L, 4, position.z);
    }
    pushEntity(L, root.id());
    return 1;
}

// scene.raycast(x1, y1, z1, x2, y2, z2) -> {entity, x, y, z, nx, ny, nz, fraction} ou nil
int sceneRaycast(lua_State* L) {
    const glm::vec3 from{checkFloat(L, 1), checkFloat(L, 2), checkFloat(L, 3)};
    const glm::vec3 to{checkFloat(L, 4), checkFloat(L, 5), checkFloat(L, 6)};
    Scene& scene = requireScene(L);
    const PhysicsWorld* physics = scene.physics();
    const auto hit = physics ? physics->raycast(from, to) : std::nullopt;
    if (!hit) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 8);
    if (hit->entity != entt::null && scene.registry().valid(hit->entity)) {
        pushEntity(L, scene.wrap(hit->entity).id());
        lua_setfield(L, -2, "entity");
    }
    const std::pair<const char*, float> fields[] = {
        {"x", hit->point.x},   {"y", hit->point.y},   {"z", hit->point.z},   {"nx", hit->normal.x},
        {"ny", hit->normal.y}, {"nz", hit->normal.z}, {"fraction", hit->fraction}};
    for (const auto& [name, value] : fields) {
        lua_pushnumber(L, value);
        lua_setfield(L, -2, name);
    }
    return 1;
}

int sceneTime(lua_State* L) {
    lua_pushnumber(L, State::from(L).elapsed);
    return 1;
}

int sceneGravity(lua_State* L) {
    pushVec3(L, requireScene(L).physicsSettings().gravity);
    return 3;
}

int sceneSetGravity(lua_State* L) {
    Scene& scene = requireScene(L);
    const glm::vec3 gravity{checkFloat(L, 1), checkFloat(L, 2), checkFloat(L, 3)};
    scene.physicsSettings().gravity = gravity;
    if (PhysicsWorld* physics = scene.physics()) {
        physics->setGravity(gravity);
    }
    return 0;
}

// ---- camera -----------------------------------------------------------------
// Câmera principal do jogo (a de CameraComponent.primary, ou a primeira).
CameraStateComponent& requireCamera(lua_State* L, entt::entity* handle = nullptr) {
    Scene& scene = requireScene(L);
    auto& registry = scene.registry();
    CameraStateComponent* found = nullptr;
    for (const entt::entity e : scene.entities()) {
        const auto* camera = registry.try_get<CameraComponent>(e);
        auto* state = registry.try_get<CameraStateComponent>(e);
        if (!camera || !state) {
            continue;
        }
        if (!found || camera->primary) {
            found = state;
            if (handle) {
                *handle = e;
            }
            if (camera->primary) {
                break;
            }
        }
    }
    if (!found) {
        luaL_error(L, "a cena não tem câmera de jogo (adicione o componente Câmera)");
    }
    return *found;
}

std::uint64_t nextShotId() {
    static std::uint64_t counter = 0;
    return 0x5C00000000000000ull + ++counter; // nunca igual ao id de uma zona
}

// Entidade (ou nome) com Zona de câmera.
Entity checkZone(lua_State* L, int index) {
    Scene& scene = requireScene(L);
    Entity zone = lua_type(L, index) == LUA_TSTRING ? scene.findByName(lua_tostring(L, index)) : checkEntity(L, index);
    if (!zone) {
        luaL_error(L, "zona de câmera não encontrada: %s", luaL_tolstring(L, index, nullptr));
    }
    if (!zone.has<CameraZoneComponent>()) {
        luaL_error(L, "'%s' não tem o componente Zona de câmera", zone.name().c_str());
    }
    return zone;
}

// camera.shot(zona [, mistura]): usa a tomada da zona até camera.release().
int cameraShot(lua_State* L) {
    Entity zone = checkZone(L, 1);
    CameraStateComponent& state = requireCamera(L);
    state.scripted.kind = CameraScriptShot::Kind::Zone;
    state.scripted.zone = zone.id();
    state.scripted.blend = lua_isnoneornil(L, 2) ? -1.0f : std::max(checkFloat(L, 2), 0.0f);
    state.scripted.id = nextShotId();
    return 0;
}

// camera.fixed(x, y, z [, mistura]): câmera parada no ponto, olhando o alvo.
int cameraFixed(lua_State* L) {
    const glm::vec3 position{checkFloat(L, 1), checkFloat(L, 2), checkFloat(L, 3)};
    CameraStateComponent& state = requireCamera(L);
    state.scripted.kind = CameraScriptShot::Kind::Fixed;
    state.scripted.zone = UUID::null();
    state.scripted.position = position;
    state.scripted.blend = lua_isnoneornil(L, 4) ? -1.0f : std::max(checkFloat(L, 4), 0.0f);
    state.scripted.id = nextShotId();
    return 0;
}

// camera.target(entidade | nil): olha/segue outra entidade; nil volta ao alvo da câmera.
int cameraTarget(lua_State* L) {
    CameraStateComponent& state = requireCamera(L);
    state.scriptTarget = lua_isnoneornil(L, 1) ? UUID::null() : checkEntity(L, 1).id();
    return 0;
}

// camera.release([mistura]): volta às zonas e ao alvo normais.
int cameraRelease(lua_State* L) {
    CameraStateComponent& state = requireCamera(L);
    const bool hadShot = state.scripted.kind != CameraScriptShot::Kind::None;
    state.scripted = {};
    state.scriptTarget = UUID::null();
    if (hadShot && !lua_isnoneornil(L, 1)) {
        state.releaseBlend = std::max(checkFloat(L, 1), 0.0f);
    }
    return 0;
}

// camera.shake(força [, duração]): tremor de impacto, força de 0 a 1.
int cameraShake(lua_State* L) {
    requireCamera(L).rig.shake(checkFloat(L, 1), optFloat(L, 2, 0.4f));
    return 0;
}

// camera.zone(): entidade da zona em uso, ou nil.
int cameraZone(lua_State* L) {
    Scene& scene = requireScene(L);
    const CameraStateComponent& state = requireCamera(L);
    pushEntityOrNil(L, state.zone != entt::null && scene.registry().valid(state.zone) ? scene.wrap(state.zone) : Entity{});
    return 1;
}

// camera.position(): posição da lente x, y, z.
int cameraPosition(lua_State* L) {
    pushVec3(L, requireCamera(L).rig.position());
    return 3;
}

// camera.scripted(): true enquanto uma tomada de script está valendo.
int cameraScripted(lua_State* L) {
    lua_pushboolean(L, requireCamera(L).scripted.kind != CameraScriptShot::Kind::None);
    return 1;
}

// scene.playSound("sons/moeda.wav", x, y, z [, volume]): som avulso, posicional.
int scenePlaySound(lua_State* L) {
    Scene& scene = requireScene(L);
    SoundRequest request;
    request.clip = luaL_checkstring(L, 1);
    request.position = {optFloat(L, 2, 0.0f), optFloat(L, 3, 0.0f), optFloat(L, 4, 0.0f)};
    request.volume = std::clamp(optFloat(L, 5, 1.0f), 0.0f, 4.0f);
    scene.requestSound(std::move(request));
    return 0;
}

// ---- input --------------------------------------------------------------------
int inputMoveX(lua_State* L) {
    lua_pushnumber(L, State::from(L).input.moveX);
    return 1;
}
int inputMoveY(lua_State* L) {
    lua_pushnumber(L, State::from(L).input.moveY);
    return 1;
}
int inputJumpPressed(lua_State* L) {
    lua_pushboolean(L, State::from(L).jumpPressed);
    return 1;
}
int inputJumpHeld(lua_State* L) {
    lua_pushboolean(L, State::from(L).input.jumpHeld);
    return 1;
}
int inputActionPressed(lua_State* L) {
    lua_pushboolean(L, State::from(L).actionPressed);
    return 1;
}
int inputActionHeld(lua_State* L) {
    lua_pushboolean(L, State::from(L).input.actionHeld);
    return 1;
}

// Ações nomeadas do mapa de controles: input.down("correr"), input.pressed("atacar")...
// Sem mapa (testes que só preenchem os campos do personagem), as ações embutidas vêm deles.
struct ActionQuery {
    float value = 0.0f;
    bool held = false;
    bool pressed = false;
    bool released = false;
};

ActionQuery queryAction(lua_State* L) {
    const State& state = State::from(L);
    const std::string name = luaL_checkstring(L, 1);
    ActionQuery query;
    if (const ActionState* action = state.input.action(name)) {
        query.value = action->value;
        query.held = action->held;
    } else if (state.input.actions.empty() && InputMap::isBuiltin(name)) {
        const PlayerInput& in = state.input;
        if (name == InputMap::kRight) {
            query.value = std::max(in.moveX, 0.0f);
        } else if (name == InputMap::kLeft) {
            query.value = std::max(-in.moveX, 0.0f);
        } else if (name == InputMap::kForward) {
            query.value = std::max(in.moveY, 0.0f);
        } else if (name == InputMap::kBack) {
            query.value = std::max(-in.moveY, 0.0f);
        } else if (name == InputMap::kJump) {
            query.value = in.jumpHeld ? 1.0f : 0.0f;
            query.pressed = state.jumpPressed;
        } else {
            query.value = in.actionHeld ? 1.0f : 0.0f;
            query.pressed = state.actionPressed;
        }
        query.held = query.value >= 0.5f;
        return query;
    } else if (!state.input.actions.empty()) {
        std::string names;
        for (const ActionState& known : state.input.actions) {
            names += (names.empty() ? "" : ", ") + known.name;
        }
        luaL_error(L, "a ação '%s' não existe. Crie em Janela > Controles do jogo. Ações: %s", name.c_str(),
                   names.c_str());
    }
    query.pressed = state.pressedActions.contains(name);
    query.released = state.releasedActions.contains(name);
    return query;
}

int inputDown(lua_State* L) {
    lua_pushboolean(L, queryAction(L).held);
    return 1;
}
int inputPressed(lua_State* L) {
    lua_pushboolean(L, queryAction(L).pressed);
    return 1;
}
int inputReleased(lua_State* L) {
    lua_pushboolean(L, queryAction(L).released);
    return 1;
}
int inputValue(lua_State* L) {
    lua_pushnumber(L, queryAction(L).value);
    return 1;
}

// ---- log e print ----------------------------------------------------------------
std::string joinArguments(lua_State* L) {
    std::string text;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        std::size_t length = 0;
        const char* part = luaL_tolstring(L, i, &length);
        if (i > 1) {
            text += "  ";
        }
        text.append(part, length);
        lua_pop(L, 1);
    }
    return text;
}

// Prefixo com o arquivo e a linha de quem chamou: "scripts/porta.lua:12".
std::string callerLocation(lua_State* L) {
    lua_Debug debug{};
    if (lua_getstack(L, 1, &debug) && lua_getinfo(L, "Sl", &debug) && debug.currentline > 0) {
        return std::string(debug.short_src) + ":" + std::to_string(debug.currentline);
    }
    return "script";
}

int logInfo(lua_State* L) {
    log::info("[{}] {}", callerLocation(L), joinArguments(L));
    return 0;
}
int logWarn(lua_State* L) {
    log::warn("[{}] {}", callerLocation(L), joinArguments(L));
    return 0;
}
int logError(lua_State* L) {
    log::error("[{}] {}", callerLocation(L), joinArguments(L));
    return 0;
}

// ---- require: módulos do projeto -------------------------------------------------
int projectRequire(lua_State* L) {
    std::string path = luaL_checkstring(L, 1);
    if (!path.ends_with(".lua")) {
        path += ".lua";
    }
    lua_getfield(L, LUA_REGISTRYINDEX, "izi.required");
    lua_getfield(L, -1, path.c_str());
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 1);
    State& state = State::from(L);
    const std::optional<std::string> text = state.loader.load ? state.loader.load(path) : std::nullopt;
    if (!text) {
        return luaL_error(L, "módulo não encontrado: %s", path.c_str());
    }
    const std::string chunkName = "@" + path;
    if (luaL_loadbufferx(L, text->data(), text->size(), chunkName.c_str(), "t") != LUA_OK) {
        return lua_error(L);
    }
    lua_call(L, 0, 1);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, path.c_str());
    return 1;
}

// ---- math extra ----------------------------------------------------------------------
int mathClamp(lua_State* L) {
    const lua_Number value = luaL_checknumber(L, 1);
    const lua_Number low = luaL_checknumber(L, 2);
    const lua_Number high = luaL_checknumber(L, 3);
    lua_pushnumber(L, std::min(std::max(value, low), high));
    return 1;
}
int mathLerp(lua_State* L) {
    const lua_Number a = luaL_checknumber(L, 1);
    const lua_Number b = luaL_checknumber(L, 2);
    const lua_Number t = luaL_checknumber(L, 3);
    lua_pushnumber(L, a + (b - a) * t);
    return 1;
}
int mathSign(lua_State* L) {
    const lua_Number value = luaL_checknumber(L, 1);
    lua_pushnumber(L, value > 0 ? 1 : (value < 0 ? -1 : 0));
    return 1;
}
// math.approach(atual, alvo, passo): anda até o alvo sem passar dele.
int mathApproach(lua_State* L) {
    const lua_Number current = luaL_checknumber(L, 1);
    const lua_Number target = luaL_checknumber(L, 2);
    const lua_Number step = std::abs(luaL_checknumber(L, 3));
    lua_pushnumber(L, current < target ? std::min(current + step, target) : std::max(current - step, target));
    return 1;
}

// ---- Corrotinas ---------------------------------------------------------------
// spawn(função, ...): roda a função como corrotina da instância atual. Dentro dela,
// wait(segundos) pausa sem travar o jogo. Devolve um número para cancel().
int spawnCoroutine(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    State& state = State::from(L);
    const auto owner = state.instances.find(state.current);
    if (state.current == entt::null || owner == state.instances.end()) {
        return luaL_error(L, "spawn() só funciona com o jogo rodando, dentro de um script (start, update...)");
    }
    const int count = lua_gettop(L);
    lua_State* thread = lua_newthread(L);
    Coroutine coroutine;
    coroutine.owner = state.current;
    coroutine.ownerId = owner->second.id;
    coroutine.thread = thread;
    coroutine.ref = luaL_ref(L, LUA_REGISTRYINDEX); // tira a thread da pilha
    coroutine.wake = state.elapsed;
    coroutine.id = state.nextCoroutine++;
    lua_xmove(L, thread, count); // função e argumentos
    state.coroutines.push_back(coroutine);
    const int id = coroutine.id;
    resumeCoroutine(state, state.coroutines.size() - 1, L, count - 1); // roda até o primeiro wait()
    lua_pushinteger(L, id);
    return 1;
}

int waitSeconds(lua_State* L) {
    const lua_Number seconds = luaL_optnumber(L, 1, 0.0);
    if (!lua_isyieldable(L)) {
        return luaL_error(L, "wait() só funciona dentro de spawn(function() ... end)");
    }
    lua_settop(L, 0);
    lua_pushnumber(L, seconds);
    return lua_yield(L, 1);
}

int cancelCoroutine(lua_State* L) {
    const lua_Integer id = luaL_checkinteger(L, 1);
    State& state = State::from(L);
    for (Coroutine& coroutine : state.coroutines) {
        if (coroutine.id == id && !coroutine.done) {
            coroutine.done = true; // a thread é solta no fim do passo (pode estar rodando agora)
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

void registerTable(lua_State* L, const char* name, const luaL_Reg* functions) {
    lua_newtable(L);
    luaL_setfuncs(L, functions, 0);
    lua_setglobal(L, name);
}

} // namespace

Scene& requireScene(lua_State* L) {
    State& state = State::from(L);
    if (!state.scene) {
        luaL_error(L, "a cena só pode ser usada com o jogo rodando (start, update...)");
    }
    return *state.scene;
}

void pushEntity(lua_State* L, UUID id) {
    lua_getfield(L, LUA_REGISTRYINDEX, kEntityCache);
    const auto key = static_cast<lua_Integer>(id.value());
    if (lua_rawgeti(L, -1, key) == LUA_TUSERDATA) {
        lua_remove(L, -2);
        return;
    }
    lua_pop(L, 1);
    auto* entity = static_cast<LuaEntity*>(lua_newuserdatauv(L, sizeof(LuaEntity), 0));
    entity->id = id.value();
    luaL_setmetatable(L, kEntityMeta);
    lua_pushvalue(L, -1);
    lua_rawseti(L, -3, key);
    lua_remove(L, -2);
}

bool toScriptValue(lua_State* L, int index, ScriptValue& out) {
    switch (lua_type(L, index)) {
    case LUA_TNUMBER:
        out = static_cast<double>(lua_tonumber(L, index));
        return true;
    case LUA_TBOOLEAN:
        out = lua_toboolean(L, index) != 0;
        return true;
    case LUA_TSTRING:
        out = std::string(lua_tostring(L, index));
        return true;
    default:
        return false;
    }
}

void pushScriptValue(lua_State* L, const ScriptValue& value) {
    if (const double* number = std::get_if<double>(&value)) {
        // Números inteiros voltam como inteiros (contadores, índices).
        if (std::floor(*number) == *number && std::abs(*number) < 9.0e15) {
            lua_pushinteger(L, static_cast<lua_Integer>(*number));
        } else {
            lua_pushnumber(L, *number);
        }
    } else if (const bool* flag = std::get_if<bool>(&value)) {
        lua_pushboolean(L, *flag);
    } else {
        lua_pushstring(L, std::get<std::string>(value).c_str());
    }
}

void registerApi(lua_State* L) {
    // Entidades
    static const luaL_Reg entityMethods[] = {
        {"id", entityId},
        {"valid", entityValid},
        {"name", entityName},
        {"setName", entitySetName},
        {"position", entityPosition},
        {"worldPosition", entityWorldPosition},
        {"setPosition", entitySetPosition},
        {"move", entityMove},
        {"rotation", entityRotation},
        {"setRotation", entitySetRotation},
        {"scale", entityScale},
        {"setScale", entitySetScale},
        {"velocity", entityVelocity},
        {"setVelocity", entitySetVelocity},
        {"applyImpulse", entityApplyImpulse},
        {"grounded", entityGrounded},
        {"jointAngle", entityJointAngle},
        {"jointForce", entityJointForce},
        {"jointBroken", entityJointBroken},
        {"breakJoint", entityBreakJoint},
        {"setMotor", entitySetMotor},
        {"parent", entityParent},
        {"children", entityChildren},
        {"child", entityChild},
        {"destroy", entityDestroy},
        {"script", entityScript},
        {"has", entityHas},
        {"color", entityColor},
        {"setColor", entitySetColor},
        {"emissive", entityEmissive},
        {"setEmissive", entitySetEmissive},
        {"light", entityLight},
        {"setLight", entitySetLight},
        {"setSpot", entitySetSpot},
        {"setVisible", entitySetVisible},
        {"playSound", entityPlaySound},
        {"stopSound", entityStopSound},
        {"playAnimation", entityPlayAnimation},
        {"setAnimParam", entitySetAnimParam},
        {"triggerAnim", entityTriggerAnim},
        {"animParam", entityAnimParam},
        {"animState", entityAnimState},
        {"setAnimState", entitySetAnimState},
        {"touching", entityTouching},
        {"isTouching", entityIsTouching},
        {"inside", entityInside},
        {"actorType", entityActorType},
        {"isA", entityIsA},
        {"controller", entityController},
        {"pawn", entityPawn},
        {"possess", entityPossess},
        {"unpossess", entityUnpossess},
        {"moveTo", entityMoveTo},
        {"setMove", entitySetMove},
        {"stopMove", entityStopMove},
        {"jump", entityJump},
        {"setSprint", entitySetSprint},
        {"moveStatus", entityMoveStatus},
        {"movementMode", entityMovementMode},
        {"command", entityCommand},
        {nullptr, nullptr},
    };
    luaL_newmetatable(L, kEntityMeta);
    lua_newtable(L);
    luaL_setfuncs(L, entityMethods, 0);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, entityEquals);
    lua_setfield(L, -2, "__eq");
    lua_pushcfunction(L, entityToString);
    lua_setfield(L, -2, "__tostring");
    lua_pushliteral(L, "izi.Entity");
    lua_setfield(L, -2, "__name");
    lua_pop(L, 1);

    // Cache fraco: a mesma entidade é sempre o mesmo objeto (serve de chave de tabela).
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, kEntityCache);

    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, "izi.required");

    static const luaL_Reg sceneFunctions[] = {
        {"find", sceneFind},
        {"findById", sceneFindById},
        {"create", sceneCreate},
        {"instantiate", sceneInstantiate},
        {"raycast", sceneRaycast},
        {"time", sceneTime},
        {"gravity", sceneGravity},
        {"setGravity", sceneSetGravity},
        {"playSound", scenePlaySound},
        {"spawn", sceneSpawn},
        {"player", scenePlayer},
        {"playerController", scenePlayerController},
        {nullptr, nullptr},
    };
    registerTable(L, "scene", sceneFunctions);

    static const luaL_Reg cameraFunctions[] = {
        {"shot", cameraShot},       {"fixed", cameraFixed},       {"target", cameraTarget},
        {"release", cameraRelease}, {"shake", cameraShake},       {"zone", cameraZone},
        {"position", cameraPosition}, {"scripted", cameraScripted}, {nullptr, nullptr},
    };
    registerTable(L, "camera", cameraFunctions);

    static const luaL_Reg inputFunctions[] = {
        {"moveX", inputMoveX},
        {"moveY", inputMoveY},
        {"jumpPressed", inputJumpPressed},
        {"jumpHeld", inputJumpHeld},
        {"actionPressed", inputActionPressed},
        {"actionHeld", inputActionHeld},
        {"down", inputDown},
        {"pressed", inputPressed},
        {"released", inputReleased},
        {"value", inputValue},
        {nullptr, nullptr},
    };
    registerTable(L, "input", inputFunctions);

    static const luaL_Reg logFunctions[] = {
        {"info", logInfo},
        {"warn", logWarn},
        {"error", logError},
        {nullptr, nullptr},
    };
    registerTable(L, "log", logFunctions);

    lua_pushcfunction(L, logInfo);
    lua_setglobal(L, "print");
    lua_pushcfunction(L, projectRequire);
    lua_setglobal(L, "require");
    lua_pushcfunction(L, spawnCoroutine);
    lua_setglobal(L, "spawn");
    lua_pushcfunction(L, waitSeconds);
    lua_setglobal(L, "wait");
    lua_pushcfunction(L, cancelCoroutine);
    lua_setglobal(L, "cancel");

    lua_getglobal(L, "math");
    static const luaL_Reg mathFunctions[] = {
        {"clamp", mathClamp},
        {"lerp", mathLerp},
        {"sign", mathSign},
        {"approach", mathApproach},
        {nullptr, nullptr},
    };
    luaL_setfuncs(L, mathFunctions, 0);
    lua_pop(L, 1);
}

} // namespace izi::script
