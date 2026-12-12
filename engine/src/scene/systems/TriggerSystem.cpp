#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>

namespace izi {

const char* triggerTargetKey(TriggerTarget target) {
    switch (target) {
    case TriggerTarget::Player: return "player";
    case TriggerTarget::Characters: return "characters";
    case TriggerTarget::Anything: return "anything";
    }
    return "player";
}

const char* triggerTargetLabel(TriggerTarget target) {
    switch (target) {
    case TriggerTarget::Player: return "Jogador";
    case TriggerTarget::Characters: return "Personagens";
    case TriggerTarget::Anything: return "Tudo que se move";
    }
    return "Jogador";
}

namespace systems {

namespace {

bool accepts(const entt::registry& registry, entt::entity e, TriggerTarget target) {
    const auto* character = registry.try_get<CharacterControllerComponent>(e);
    switch (target) {
    case TriggerTarget::Player:
        // Pawn: vale quem um PlayerController possui agora; personagem antigo: a opção "Jogador".
        if (registry.all_of<PawnComponent>(e)) {
            const auto* pawn = registry.try_get<PawnStateComponent>(e);
            return pawn && pawn->byPlayer;
        }
        return character && character->playerControlled;
    case TriggerTarget::Characters: return character != nullptr;
    case TriggerTarget::Anything: return true;
    }
    return false;
}

} // namespace

void updateTriggers(Scene& scene) {
    const PhysicsWorld* physics = scene.physics();
    if (!physics) {
        return;
    }
    entt::registry& registry = scene.registry();
    for (const entt::entity e : registry.view<TriggerComponent>(entt::exclude<TriggerStateComponent>)) {
        registry.emplace<TriggerStateComponent>(e); // gatilho criado durante o jogo
    }
    for (auto [e, trigger, state] : registry.view<TriggerComponent, TriggerStateComponent>().each()) {
        state.previous = std::move(state.inside);
        state.inside.clear();

        // Caixa no mundo: posição, rotação e escala da entidade (sem cisalhamento).
        const glm::mat4 world = scene.worldMatrix(e, false);
        glm::vec3 axes[3] = {glm::vec3(world[0]), glm::vec3(world[1]), glm::vec3(world[2])};
        glm::vec3 scale{1.0f};
        for (int i = 0; i < 3; ++i) {
            scale[i] = glm::length(axes[i]);
            if (scale[i] > 1e-8f) {
                axes[i] /= scale[i];
            }
        }
        if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 0.0f) {
            axes[0] = -axes[0];
        }
        const glm::quat rotation = glm::normalize(glm::quat_cast(glm::mat3(axes[0], axes[1], axes[2])));
        const glm::vec3 center = glm::vec3(world * glm::vec4(trigger.offset, 1.0f));
        const glm::vec3 half = glm::abs(trigger.size * scale) * 0.5f;

        for (const entt::entity other : physics->overlapBox(center, rotation, half)) {
            if (other == e || !registry.valid(other) || !accepts(registry, other, trigger.target)) {
                continue;
            }
            const UUID id = registry.get<IdComponent>(other).id;
            // "Uma vez": depois de disparar, só acompanha quem já estava dentro até sair.
            if (trigger.once && state.fired &&
                std::find(state.previous.begin(), state.previous.end(), id) == state.previous.end()) {
                continue;
            }
            state.inside.push_back(id);
        }
        if (trigger.once && !state.inside.empty()) {
            state.fired = true;
        }
    }
}

} // namespace systems
} // namespace izi
