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



// Troca de clipe: o atual vira "anterior" e some aos poucos (crossfade).
void enterClip(AnimatorStateComponent& state, const std::string& clip, bool loop, float crossfade) {
    const bool first = state.clip.empty();
    state.previousClip = state.clip;
    state.previousTime = state.time;
    state.previousLoop = state.loop;
    state.clip = clip;
    state.time = 0.0f;
    state.loop = loop;
    state.blend = first || crossfade <= 0.0f ? 1.0f : 0.0f;
}

// Parâmetros automáticos do personagem (sobrescrevem os de mesmo nome a cada quadro).
void writeCharacterParams(AnimParamValues& params, const CharacterStateComponent& character,
                          const CharacterControllerComponent* controller) {
    const float speed = character.grounded ? glm::length(glm::vec2(character.velocity)) : 0.0f;
    const float runSpeed = controller ? std::max(controller->runSpeed, 0.1f) : 5.0f;
    params[kParamSpeed] = speed;
    params[kParamVerticalSpeed] = character.grounded ? 0.0f : character.velocity.z;
    params[kParamGrounded] = character.grounded ? 1.0f : 0.0f;
    params[kParamPace] = std::clamp(speed / runSpeed, 0.5f, 1.5f);
    params[kParamSprinting] = character.mode == MovementMode::Sprinting ? 1.0f : 0.0f;
}

// Um quadro da máquina de estados: entra no estado inicial, segue no máximo uma
// transição (gatilhos usados voltam a 0) e devolve a velocidade do estado atual.
float stepGraph(const Scene& scene, entt::entity e, const AnimatorComponent& animator, AnimatorStateComponent& state) {
    const AnimationGraph& graph = animator.graph;
    const auto* renderer = scene.registry().try_get<MeshRendererComponent>(e);
    const auto duration = [&](const std::string& clip) {
        return renderer ? scene.clipDuration(renderer->mesh, clip) : -1.0f;
    };
    for (const AnimParam& param : graph.params) {
        state.params.try_emplace(param.name, param.value);
    }

    const AnimStateNode* node = graph.findState(state.node);
    if (!state.forcedNode.empty()) {
        if (const AnimStateNode* forced = graph.findState(state.forcedNode)) {
            node = forced;
            state.node = forced->name;
            enterClip(state, forced->clip, forced->loop, animator.crossfade);
        }
        state.forcedNode.clear();
    }
    if (!node) {
        node = graph.entryState();
        if (!node) {
            return 0.0f;
        }
        state.node = node->name;
        enterClip(state, node->clip, node->loop, 0.0f);
    }

    const float length = duration(state.clip);
    const float normalized = length > 0.0f ? state.time / length : -1.0f;
    if (const int index = pickAnimTransition(graph, state.node, state.params, normalized); index >= 0) {
        const AnimTransition& transition = graph.transitions[static_cast<std::size_t>(index)];
        for (const AnimCondition& condition : transition.conditions) {
            const AnimParam* param = graph.findParam(condition.param);
            if (param && param->type == AnimParamType::Trigger) {
                state.params[condition.param] = 0.0f; // gatilho consumido
            }
        }
        node = graph.findState(transition.to);
        state.node = node->name;
        enterClip(state, node->clip, node->loop, transition.crossfade);
    }

    float rate = node->speed;
    if (!node->speedParam.empty()) {
        const auto it = state.params.find(node->speedParam);
        rate *= it != state.params.end() ? it->second : 1.0f;
    }
    return rate;
}

} // namespace

void updateAnimators(Scene& scene, float dt) {
    entt::registry& registry = scene.registry();
    for (auto [e, animator, state] :
         registry.view<AnimatorComponent, AnimatorStateComponent>().each()) {
        const CharacterControllerComponent* controller = nullptr;
        const CharacterStateComponent* character = findCharacter(scene, e, &controller);

        float rate = 1.0f;
        if (animator.graph.enabled && !animator.graph.states.empty()) {
            if (character) {
                writeCharacterParams(state.params, *character, controller);
            }
            rate = stepGraph(scene, e, animator, state);
        } else {
            state.node.clear();
            const Choice choice = chooseClip(animator, character, controller);
            if (*choice.clip != state.clip) {
                enterClip(state, *choice.clip, choice.loop, animator.crossfade);
            }
            state.loop = choice.loop;
            rate = choice.rate;
        }

        const float step = dt * animator.speed;
        const float before = state.time;
        state.time += step * rate;
        state.previousTime += step;
        // Velocidade ou parâmetro NaN/infinito vindo de script não pode envenenar o tempo para sempre.
        if (!std::isfinite(state.time)) {
            state.time = 0.0f;
        }
        if (!std::isfinite(state.previousTime)) {
            state.previousTime = 0.0f;
        }
        if (state.blend < 1.0f) {
            state.blend = std::min(1.0f, state.blend + dt / std::max(animator.crossfade, 1e-3f));
        }

        // Eventos do clipe atual entre o tempo anterior e o novo.
        if (!animator.graph.events.empty()) {
            const auto* renderer = registry.try_get<MeshRendererComponent>(e);
            const float length = renderer ? scene.clipDuration(renderer->mesh, state.clip) : -1.0f;
            // Ao entrar no clipe neste quadro, um evento em 0 também vale.
            const float from = before == 0.0f && state.time > 0.0f ? -1e-6f : before;
            collectAnimEvents(animator.graph, state.clip, from, state.time, length, state.loop, state.events);
            if (state.events.size() > 64) {
                state.events.erase(state.events.begin(), state.events.end() - 64); // ninguém está ouvindo
            }
        }
    }
}

} // namespace izi::systems
