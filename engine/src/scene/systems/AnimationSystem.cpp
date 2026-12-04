#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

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
    const float speedX = std::abs(character->velocity.x);
    if (!character->grounded) {
        return character->velocity.y > 0.0f ? Choice{&animator.jumpClip, 1.0f, false}
                                             : Choice{&animator.fallClip, 1.0f, true};
    }
    if (speedX > 0.3f) {
        const float runSpeed = controller ? std::max(controller->runSpeed, 0.1f) : 6.0f;
        return {&animator.runClip, std::clamp(speedX / runSpeed, 0.5f, 1.5f), true};
    }
    return {&animator.idleClip, 1.0f, true};
}

float approachAngle(float current, float target, float maxStep) {
    float delta = std::fmod(target - current + 540.0f, 360.0f) - 180.0f;
    delta = std::clamp(delta, -maxStep, maxStep);
    return current + delta;
}

} // namespace

void updateAnimators(Scene& scene, float dt) {
    entt::registry& registry = scene.registry();
    for (auto [e, animator, state, transform] :
         registry.view<AnimatorComponent, AnimatorStateComponent, TransformComponent>().each()) {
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

        // Vira o modelo para o lado do movimento (+90° = olhando para +X).
        if (animator.faceMovement && character) {
            const float vx = character->velocity.x;
            if (std::abs(character->moveInput) > 0.1f || std::abs(vx) > 0.5f) {
                const float direction = std::abs(character->moveInput) > 0.1f ? character->moveInput : vx;
                const float target = direction > 0.0f ? 90.0f : -90.0f;
                state.yaw = approachAngle(state.yaw, target, 900.0f * dt);
            }
            transform.rotation.y = state.yaw;
        }
    }
}

} // namespace izi::systems
