// Movimento de plataforma do personagem e colisão 2D contra a camada de jogo.
// Colisão AABB simples; será substituída pelo Jolt Physics (veja o roadmap).

#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace izi::systems {

namespace {

struct Box {
    glm::vec2 center;
    glm::vec2 half;
};

Box colliderBox(const TransformComponent& transform, const BoxCollider2DComponent& collider) {
    const glm::vec2 scale{transform.scale};
    return {glm::vec2(transform.position) + collider.offset * scale,
            glm::abs(collider.size * scale) * 0.5f};
}

// Colisor de uma entidade filha: usa a matriz do mundo (posição e escala acumuladas).
Box colliderBox(const glm::mat4& world, const BoxCollider2DComponent& collider) {
    const glm::vec2 scale{glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1]))};
    const glm::vec4 center = world * glm::vec4(collider.offset, 0.0f, 1.0f);
    return {glm::vec2(center), glm::abs(collider.size * scale) * 0.5f};
}

// Margem para que caixas apenas encostadas (ex.: personagem rente a uma parede) não sejam
// consideradas sobrepostas por erro de arredondamento de float.
constexpr float kContactSkin = 1e-4f;

bool overlaps(const Box& a, const Box& b) {
    return std::abs(a.center.x - b.center.x) < a.half.x + b.half.x - kContactSkin &&
           std::abs(a.center.y - b.center.y) < a.half.y + b.half.y - kContactSkin;
}

float approach(float value, float target, float step) {
    return value < target ? std::min(value + step, target) : std::max(value - step, target);
}

DepthLayer layerOf(const entt::registry& registry, entt::entity handle) {
    const auto* layer = registry.try_get<LayerComponent>(handle);
    return layer ? layer->layer : DepthLayer::Gameplay;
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
    auto& registry = scene.registry();

    std::vector<Box> solids;
    for (auto [e, transform, collider] :
         registry.view<TransformComponent, BoxCollider2DComponent>(
                     entt::exclude<CharacterControllerComponent>)
             .each()) {
        if (layerOf(registry, e) == DepthLayer::Gameplay) {
            solids.push_back(registry.all_of<ParentComponent>(e)
                                 ? colliderBox(scene.worldMatrix(e), collider)
                                 : colliderBox(transform, collider));
        }
    }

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
        if (state.jumpBuffer > 0.0f && state.coyote > 0.0f) {
            state.velocity.y = controller.jumpSpeed;
            ++state.jumps;
            state.jumpBuffer = 0.0f;
            state.coyote = 0.0f;
            state.grounded = false;
        }

        // Soltar o botão no meio da subida aumenta a gravidade: pulo de altura variável.
        const bool rising = state.velocity.y > 0.0f;
        const float gravity = (rising && !state.jumpHeld)
                                  ? controller.gravity * controller.jumpCutMultiplier
                                  : controller.gravity;
        state.velocity.y = std::max(state.velocity.y - gravity * dt, -controller.maxFallSpeed);

        // --- movimento com colisão, um eixo por vez
        Box self = colliderBox(transform, collider);
        const glm::vec2 offset = self.center - glm::vec2(transform.position);

        self.center.x += state.velocity.x * dt;
        for (const Box& solid : solids) {
            if (overlaps(self, solid)) {
                self.center.x = state.velocity.x > 0.0f
                                    ? solid.center.x - solid.half.x - self.half.x
                                    : solid.center.x + solid.half.x + self.half.x;
                state.velocity.x = 0.0f;
            }
        }

        const bool wasGrounded = state.grounded;
        state.grounded = false;
        self.center.y += state.velocity.y * dt;
        for (const Box& solid : solids) {
            if (overlaps(self, solid)) {
                if (state.velocity.y <= 0.0f) {
                    self.center.y = solid.center.y + solid.half.y + self.half.y;
                    if (!wasGrounded && !state.grounded) {
                        ++state.landings;
                        state.landingSpeed = -state.velocity.y;
                    }
                    state.grounded = true;
                } else {
                    self.center.y = solid.center.y - solid.half.y - self.half.y;
                }
                state.velocity.y = 0.0f;
            }
        }

        transform.position = glm::vec3(self.center - offset, planeZ);

        // --- caiu do mundo: volta ao início sem interpolar (teleporte)
        if (transform.position.y < controller.killY) {
            transform.position = state.spawn;
            state.velocity = glm::vec3(0.0f);
            state.grounded = false;
            if (auto* interpolation = registry.try_get<InterpolationComponent>(e)) {
                interpolation->previous = transform.position;
                interpolation->render = transform.position;
            }
        }
    }
}

} // namespace izi::systems
