// Câmera cinematográfica: escolhe a tomada (zonas de câmera) e atualiza o rig.

#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

namespace izi::systems {

namespace {

constexpr float kZoneHysteresis = 0.3f; // m de folga para sair da zona atual

// Matriz da zona sem escala (a caixa tem o próprio tamanho).
glm::mat4 rigidWorld(const Scene& scene, entt::entity e) {
    glm::mat4 world = scene.worldMatrix(e, false);
    for (int i = 0; i < 3; ++i) {
        const float length = glm::length(glm::vec3(world[i]));
        if (length > 1e-6f) {
            world[i] /= length;
        }
    }
    return world;
}

} // namespace

entt::entity findCameraZone(const Scene& scene, const glm::vec3& point, entt::entity current) {
    const entt::registry& registry = scene.registry();
    entt::entity best = entt::null;
    int bestPriority = 0;
    float bestVolume = 0.0f;
    for (entt::entity e : scene.entities()) { // ordem da cena: resultado determinístico
        const auto* zone = registry.try_get<CameraZoneComponent>(e);
        if (!zone) {
            continue;
        }
        const glm::vec3 local = glm::vec3(glm::inverse(rigidWorld(scene, e)) * glm::vec4(point, 1.0f));
        const glm::vec3 half = glm::abs(zone->size) * 0.5f + (e == current ? kZoneHysteresis : 0.0f);
        if (std::abs(local.x) > half.x || std::abs(local.y) > half.y || std::abs(local.z) > half.z) {
            continue;
        }
        const float volume = half.x * half.y * half.z;
        const bool better = best == entt::null || zone->priority > bestPriority ||
                            (zone->priority == bestPriority &&
                             (e == current || (best != current && volume < bestVolume)));
        if (better) {
            best = e;
            bestPriority = zone->priority;
            bestVolume = volume;
        }
    }
    return best;
}

CameraShot cameraShot(const Scene& scene, const CameraComponent& camera, entt::entity zone) {
    CameraShot shot;
    shot.framing = camera.framing;
    const entt::registry& registry = scene.registry();
    const auto* component = zone != entt::null ? registry.try_get<CameraZoneComponent>(zone) : nullptr;
    if (!component) {
        return shot;
    }
    const glm::mat4 world = rigidWorld(scene, zone);
    auto toWorld = [&](const glm::vec3& p) { return glm::vec3(world * glm::vec4(p, 1.0f)); };
    shot.id = registry.get<IdComponent>(zone).id.value();
    shot.mode = component->mode;
    shot.framing = component->framing;
    shot.blendTime = component->blendTime;
    shot.anchor = glm::vec3(world[3]);
    shot.fixedPosition = toWorld(component->fixedPosition);
    shot.railStart = toWorld(component->railStart);
    shot.railEnd = toWorld(component->railEnd);
    return shot;
}

CameraTarget cameraTarget(const Scene& scene, entt::entity target) {
    CameraTarget result;
    if (target == entt::null) {
        return result;
    }
    result.position = scene.worldPosition(target);
    if (const auto* character = scene.registry().try_get<CharacterStateComponent>(target)) {
        result.velocity = character->velocity;
        result.grounded = character->grounded;
    }
    return result;
}

void updateCameras(Scene& scene, float dt) {
    auto& registry = scene.registry();
    for (auto [e, camera, state] : registry.view<CameraComponent, CameraStateComponent>().each()) {
        const entt::entity target = scene.handleOf(camera.target);
        const CameraTarget focus = cameraTarget(scene, target);
        const entt::entity zone = target != entt::null ? findCameraZone(scene, focus.position, state.zone) : entt::null;
        CameraShot shot = cameraShot(scene, camera, zone);
        if (zone == entt::null && state.zone != entt::null) {
            // Saindo de uma zona: volta no tempo da zona que ficou para trás.
            if (const auto* previous = registry.try_get<CameraZoneComponent>(state.zone)) {
                shot.blendTime = previous->blendTime;
            }
        }
        state.zone = zone;
        // O alvo renasceu: corte seco, sem viajar pela fase atrás dele.
        const auto* character = target != entt::null ? registry.try_get<CharacterStateComponent>(target) : nullptr;
        if (character && character->respawns != state.targetRespawns) {
            state.targetRespawns = character->respawns;
            state.rig.reset(shot, camera.follow, focus);
        } else {
            state.rig.update(shot, camera.follow, focus, dt);
        }

        if (auto* transform = registry.try_get<TransformComponent>(e); transform && scene.parentOf(e) == entt::null) {
            transform->position = state.rig.position();
            transform->rotation = glm::degrees(glm::eulerAngles(state.rig.rotation()));
        }
    }
}

} // namespace izi::systems
