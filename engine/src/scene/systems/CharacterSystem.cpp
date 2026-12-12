// Movimento do personagem em 3D: anda livre no chão (X e Y, relativo à câmera), pula e
// cai em Z (coyote time, buffer, altura variável) e vira para onde anda. A colisão fica
// com o PhysicsWorld (CharacterVirtual da Jolt).

#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/CameraRig.h"
#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>

namespace izi::systems {

namespace {

constexpr float kInputYawSpeed = 60.0f; // graus/s: a base da entrada segue a câmera aos poucos

// Diferença angular em (-180, 180].
float angleDelta(float from, float to) {
    return std::remainder(to - from, 360.0f);
}

float approachAngle(float current, float target, float maxStep) {
    return current + std::clamp(angleDelta(current, target), -maxStep, maxStep);
}

glm::vec2 approach(glm::vec2 value, glm::vec2 target, float step) {
    const glm::vec2 delta = target - value;
    const float length = glm::length(delta);
    return length <= step || length < 1e-6f ? target : value + delta * (step / length);
}

CharacterCapsule capsuleOf(const entt::registry& registry, entt::entity e, const TransformComponent& transform) {
    CharacterCapsule capsule;
    const glm::vec3 scale = glm::abs(transform.scale);
    if (const auto* collider = registry.try_get<CapsuleColliderComponent>(e)) {
        capsule.radius = std::abs(collider->radius) * std::max(scale.x, scale.y);
        capsule.height = std::abs(collider->height) * scale.z;
        capsule.offset = collider->offset * scale;
    } else {
        capsule.radius *= std::max(scale.x, scale.y);
        capsule.height *= scale.z;
        capsule.offset *= scale;
    }
    return capsule;
}

} // namespace

void updateCharacterInput(Scene& scene, float dt, const PlayerInput& input) {
    auto& registry = scene.registry();
    const float cameraYaw = scene.cameraYaw().value_or(0.0f);
    for (auto [e, controller, state] : registry.view<CharacterControllerComponent, CharacterStateComponent>().each()) {
        state.jumpBuffer = std::max(state.jumpBuffer - dt, 0.0f);
        // De onde vem o comando: com PawnComponent, do Controller que possui o Pawn (sem
        // dono, comando zerado: para). Sem Pawn, o personagem antigo com "Jogador" marcado lê
        // a entrada direto, como sempre.
        PawnCommand command;
        if (registry.all_of<PawnComponent>(e)) {
            const auto* pawn = registry.try_get<PawnStateComponent>(e);
            command = pawn ? pawn->command : PawnCommand{};
        } else if (controller.playerControlled) {
            command.move = {input.moveX, input.moveY};
            command.jumpPressed = input.jumpPressed;
            command.jumpHeld = input.jumpHeld;
        } else {
            continue;
        }
        glm::vec2 move = command.move;
        if (!std::isfinite(move.x) || !std::isfinite(move.y)) {
            move = glm::vec2(0.0f);
        }
        const float length = glm::length(move);
        if (length > 1.0f) {
            move /= length;
        }
        state.moveInput = move;
        state.sprinting = command.sprint;
        if (!command.cameraRelative) {
            state.inputYaw = 0.0f; // X/Y do mundo (IA): base fixa, sem acompanhar a câmera
            state.inputYawReady = false;
        } else if (!state.inputYawReady || length < 0.1f) {
            // Parado, a entrada adota o ângulo da câmera na hora. Andando, acompanha devagar:
            // uma troca de tomada não muda de repente a direção de quem segura o direcional.
            state.inputYaw = cameraYaw;
            state.inputYawReady = true;
        } else {
            state.inputYaw = approachAngle(state.inputYaw, cameraYaw, kInputYawSpeed * dt);
        }
        state.jumpHeld = command.jumpHeld;
        if (command.jumpPressed) {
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
    auto characters = registry.view<TransformComponent, CharacterControllerComponent, CharacterStateComponent>();
    for (auto [e, transform, controller, state] : characters.each()) {
        // --- direção desejada (no mundo), a partir da entrada relativa à câmera
        const glm::vec3 right = cameraRight(state.inputYaw);
        const glm::vec2 right2{right.x, right.y};
        const glm::vec2 ahead2{-right.y, right.x};
        const glm::vec2 direction = right2 * state.moveInput.x + ahead2 * state.moveInput.y;
        const float speed = state.sprinting ? std::max(controller.sprintSpeed, controller.runSpeed) : controller.runSpeed;
        const glm::vec2 wish = direction * speed;
        const bool steering = glm::length(direction) > 1e-3f;
        state.desiredDirection = steering ? glm::normalize(direction) : glm::vec2(0.0f);

        // --- velocidade no chão (vetorial: curvas suaves, sem patinar nas diagonais). Sem
        // comando de andar, freia com a desaceleração; no ar, vale o controle no ar.
        const float acceleration = !state.grounded ? controller.airAcceleration
                                   : steering      ? controller.groundAcceleration
                                                   : controller.groundDeceleration;
        const glm::vec2 horizontal = approach(glm::vec2(state.velocity), wish, acceleration * dt);
        state.velocity.x = horizontal.x;
        state.velocity.y = horizontal.y;

        // --- pulo
        state.coyote = state.grounded ? controller.coyoteTime : std::max(state.coyote - dt, 0.0f);
        bool jumped = false;
        if (state.jumpBuffer > 0.0f && state.coyote > 0.0f) {
            state.velocity.z = controller.jumpSpeed;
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

        // --- gravidade
        if (state.grounded && !jumped) {
            state.velocity.z = 0.0f; // apoiado: a gravidade não acumula (nem escorrega em rampas)
        } else {
            // Soltar o botão no meio da subida aumenta a gravidade: pulo de altura variável.
            const bool rising = state.velocity.z > 0.0f;
            if (!rising) {
                state.launched = false;
            }
            const float gravity = (rising && !state.jumpHeld && !state.launched)
                                      ? controller.gravity * controller.jumpCutMultiplier
                                      : controller.gravity;
            state.velocity.z = std::max(state.velocity.z - gravity * dt, -controller.maxFallSpeed);
        }

        // --- movimento com colisão (paredes, rampas, degraus, objetos, plataformas)
        physics->moveCharacter(e, controller, state, transform.position, capsuleOf(registry, e, transform), jumped,
                               dt);

        // --- vira para onde anda (o modelo, filho ou na própria entidade, gira junto)
        if (controller.faceMovement) {
            const bool turning = glm::length(state.moveInput) > 0.1f;
            const glm::vec2 facing = turning ? wish : glm::vec2(state.velocity);
            if (glm::length(facing) > (turning ? 1e-3f : 0.5f)) {
                // Modelos olham para -Y (para a câmera) na rotação 0.
                const float target = glm::degrees(std::atan2(facing.x, -facing.y));
                state.yaw = approachAngle(state.yaw, target, std::max(controller.turnSpeed, 1.0f) * dt);
            }
            transform.rotation.z = state.yaw;
        }

        // --- estado de movimento (animação, sons, scripts)
        const float groundSpeed = glm::length(glm::vec2(state.velocity));
        if (!state.grounded) {
            state.mode = state.velocity.z > 0.0f ? MovementMode::Jumping : MovementMode::Falling;
        } else if (groundSpeed < 0.1f) {
            state.mode = MovementMode::Idle;
        } else {
            state.mode = state.sprinting && steering ? MovementMode::Sprinting : MovementMode::Walking;
        }

        // --- caiu do mundo: volta ao início sem interpolar (teleporte)
        if (transform.position.z < controller.killZ) {
            transform.position = state.spawn;
            state.velocity = glm::vec3(0.0f);
            state.grounded = false;
            ++state.respawns;
            physics->teleportCharacter(e, state.spawn);
            if (auto* interpolation = registry.try_get<InterpolationComponent>(e)) {
                interpolation->previous = transform.position;
                interpolation->render = transform.position;
            }
        }
    }
}

} // namespace izi::systems
