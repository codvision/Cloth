#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>

namespace izi::systems {

namespace {

// Personagem que comanda o animador: a própria entidade ou o pai mais próximo.
const CharacterStateComponent* findCharacter(const Scene& scene, entt::entity e,
                                             const CharacterControllerComponent** controller) {
    const entt::registry& registry = scene.registry();
    int guard = 0;
    for (entt::entity current = e; current != entt::null && guard < 256;
         current = scene.parentOf(current), ++guard) {
        if (const auto* state = registry.try_get<CharacterStateComponent>(current)) {
            *controller = registry.try_get<CharacterControllerComponent>(current);
            return state;
        }
    }
    return nullptr;
}

struct Choice {
    const std::string* clip;
    float rate = 1.0f; // multiplica a velocidade (correr acompanha a velocidade real)
    bool loop = true;
};

Choice chooseClip(const AnimatorComponent& animator, const CharacterStateComponent* character,
                  const CharacterControllerComponent* controller) {
    if (!animator.followCharacter || !character) {
        return {&animator.clip, 1.0f, animator.loop};
    }
    const float speed = glm::length(glm::vec2(character->velocity));
    if (!character->grounded) {
        return character->velocity.z > 0.0f ? Choice{&animator.jumpClip, 1.0f, false}
                                             : Choice{&animator.fallClip, 1.0f, true};
    }
    if (speed > 0.3f) {
        const float runSpeed = controller ? std::max(controller->runSpeed, 0.1f) : 5.0f;
        return {&animator.runClip, std::clamp(speed / runSpeed, 0.5f, 1.5f), true};
    }
    return {&animator.idleClip, 1.0f, true};
}

} // namespace

void updateAnimators(Scene& scene, float dt) {
    entt::registry& registry = scene.registry();
    for (auto [e, animator, state] :
         registry.view<AnimatorComponent, AnimatorStateComponent>().each()) {
        const CharacterControllerComponent* controller = nullptr;
        const CharacterStateComponent* character = findCharacter(scene, e, &controller);
        const Choice choice = chooseClip(animator, character, controller);

        // Troca de clipe: o atual vira "anterior" e some aos poucos (crossfade).
        if (*choice.clip != state.clip) {
            const bool first = state.clip.empty();
            state.previousClip = state.clip;
            state.previousTime = state.time;
            state.previousLoop = state.loop;
            state.clip = *choice.clip;
            state.time = 0.0f;
            state.blend = first || animator.crossfade <= 0.0f ? 1.0f : 0.0f;
        }
        state.loop = choice.loop;
        const float step = dt * animator.speed;
        state.time += step * choice.rate;
        state.previousTime += step;
        if (state.blend < 1.0f) {
            state.blend = std::min(1.0f, state.blend + dt / std::max(animator.crossfade, 1e-3f));
        }
    }
}

} // namespace izi::systems
