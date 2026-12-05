// Movimento de plataforma do personagem: aceleração, pulo (coyote time, buffer, altura
// variável) e gravidade. A colisão fica com o PhysicsWorld (mover do Box2D).

#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace izi::systems {

namespace {

float approach(float value, float target, float step) {
    return value < target ? std::min(value + step, target) : std::max(value - step, target);
}

} // namespace

void updateCharacterInput(Scene& scene, float dt, const PlayerInput& input) {
    auto& registry = scene.registry();
    for (auto [e, controller, state] :
         registry.view<CharacterControllerComponent, CharacterStateComponent>().each()) {
        state.jumpBuffer = std::max(state.jumpBuffer - dt, 0.0f);
        if (!controller.playerControlled) {
            continue;
        }
        state.moveInput = std::clamp(input.moveX, -1.0f, 1.0f);
        state.jumpHeld = input.jumpHeld;
        if (input.jumpPressed) {
            state.jumpBuffer = controller.jumpBufferTime;
        }
    }
}

void stepCharacters(Scene& scene, float dt) {
    PhysicsWorld* physics = scene.physics();
    if (!physics) {
        return;
    }
    auto& registry = scene.registry();
    const float planeZ = scene.gameplayPlane().z;
    auto characters = registry.view<TransformComponent, BoxCollider2DComponent,
                                    CharacterControllerComponent, CharacterStateComponent>();
    for (auto [e, transform, collider, controller, state] : characters.each()) {
        // --- velocidade
        const float acceleration =
            state.grounded ? controller.groundAcceleration : controller.airAcceleration;
        state.velocity.x = approach(state.velocity.x, state.moveInput * controller.runSpeed,
                                    acceleration * dt);

        state.coyote = state.grounded ? controller.coyoteTime : std::max(state.coyote - dt, 0.0f);
        bool jumped = false;
        if (state.jumpBuffer > 0.0f && state.coyote > 0.0f) {
            state.velocity.y = controller.jumpSpeed;
            ++state.jumps;
            state.jumpBuffer = 0.0f;
            state.coyote = 0.0f;
            jumped = true;
        }
        if (state.launchPending) {
            state.launchPending = false;
            state.launched = true;
            state.coyote = 0.0f;
            jumped = true;
        }

        if (state.grounded && !jumped) {
            state.velocity.y = 0.0f; // apoiado: a gravidade não acumula (nem escorrega em rampas)
        } else {
            // Soltar o botão no meio da subida aumenta a gravidade: pulo de altura variável.
            const bool rising = state.velocity.y > 0.0f;
            if (!rising) {
                state.launched = false;
            }
            const float gravity = (rising && !state.jumpHeld && !state.launched)
                                      ? controller.gravity * controller.jumpCutMultiplier
                                      : controller.gravity;
            state.velocity.y = std::max(state.velocity.y - gravity * dt, -controller.maxFallSpeed);
        }

        // --- movimento com colisão (mover do Box2D: paredes, rampas, objetos)
        const glm::vec2 scale{transform.scale};
        const glm::vec2 offset = collider.offset * scale;
        const glm::vec2 halfSize = glm::abs(collider.size * scale) * 0.5f;
        glm::vec2 center = glm::vec2(transform.position) + offset;
        physics->moveCharacter(scene, e, controller, state, center, halfSize, jumped, dt);
        transform.position = glm::vec3(center - offset, planeZ);

        // --- caiu do mundo: volta ao início sem interpolar (teleporte)
        if (transform.position.y < controller.killY) {
            transform.position = state.spawn;
            state.velocity = glm::vec3(0.0f);
            state.grounded = false;
            physics->teleportCharacter(e, glm::vec2(state.spawn) + offset);
            if (auto* interpolation = registry.try_get<InterpolationComponent>(e)) {
                interpolation->previous = transform.position;
                interpolation->render = transform.position;
            }
        }
    }
}

} // namespace izi::systems
