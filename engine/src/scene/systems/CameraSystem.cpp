// Câmera cinematográfica: escolhe a tomada (zonas de câmera) e atualiza o rig.

#include "izi/geometry/Spline.h"
#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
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

constexpr float kMinWallDistance = 0.8f; // m: mais perto que isso a lente entraria no alvo
constexpr float kWallRecover = 2.5f;     // 1/s: volta à distância da tomada sem tranco

// Colisão com o cenário: uma esfera vai da altura da mira até a lente. Se bater, a
// câmera chega na hora para a frente da parede (nunca mostra o lado de dentro) e volta
// devagar quando o caminho abre.
void constrainToWalls(Scene& scene, const CameraComponent& camera, CameraStateComponent& state,
                      const CameraTarget& target, bool hasTarget, float dt) {
    const PhysicsWorld* physics = scene.physics();
    if (!hasTarget || !physics || !camera.follow.avoidWalls) {
        state.wallDistance = -1.0f;
        return;
    }
    const glm::vec3 eye = state.rig.position();
    const glm::vec3 origin = target.position + glm::vec3(0.0f, 0.0f, camera.framing.aimHeight);
    const glm::vec3 toEye = eye - origin;
    const float full = glm::length(toEye);
    if (full < kMinWallDistance) {
        state.wallDistance = -1.0f;
        return;
    }
    float allowed = full;
    // Só o que se vê: limites invisíveis da fase (que seguram o jogador) não empurram a lente.
    const entt::registry& registry = scene.registry();
    const auto visible = [&registry](entt::entity e) {
        const auto* mesh = registry.try_get<MeshRendererComponent>(e);
        return mesh && mesh->visible;
    };
    if (const auto fraction = physics->sphereCastStatic(origin, eye, camera.follow.wallRadius, visible)) {
        allowed = std::max(full * *fraction, kMinWallDistance);
    }
    float current = state.wallDistance < 0.0f ? full : std::min(state.wallDistance, full);
    if (allowed < current) {
        current = allowed; // bater: na hora
    } else {
        current += (allowed - current) * (1.0f - std::exp(-kWallRecover * dt)); // abrir: devagar
    }
    if (full - current < 1e-3f) {
        state.wallDistance = -1.0f;
        return;
    }
    state.wallDistance = current;
    state.rig.constrainEye(origin + toEye * (current / full));
}

} // namespace

entt::entity findCameraZone(const Scene& scene, const glm::vec3& point, entt::entity current) {
    const entt::registry& registry = scene.registry();
    entt::entity best = entt::null;
    int bestPriority = 0;
    float bestVolume = 0.0f;
    for (entt::entity e : scene.entities()) { // ordem da cena: resultado determinístico
        const auto* zone = registry.try_get<CameraZoneComponent>(e);
        if (!zone || zone->scriptOnly) {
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
    if (component->mode == CameraMode::Rail) {
        std::vector<glm::vec3> points;
        points.reserve(component->railPoints.size());
        for (const glm::vec3& p : component->railPoints) {
            points.push_back(toWorld(p));
        }
        shot.rail = spline::sample(points);
    }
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
        entt::entity target = scene.handleOf(camera.target);
        if (const entt::entity other = scene.handleOf(state.scriptTarget); other != entt::null) {
            target = other; // camera.target(): olha outra coisa por um tempo
        }
        const CameraTarget focus = cameraTarget(scene, target);
        entt::entity zone = entt::null;
        CameraShot shot;
        const CameraScriptShot& scripted = state.scripted;
        const entt::entity scriptedZone = scene.handleOf(scripted.zone);
        if (scripted.kind == CameraScriptShot::Kind::Zone && scriptedZone != entt::null &&
            registry.all_of<CameraZoneComponent>(scriptedZone)) {
            zone = scriptedZone;
            shot = cameraShot(scene, camera, zone);
            shot.id ^= scripted.id; // pedir de novo a mesma zona ainda é uma tomada nova
            if (scripted.blend >= 0.0f) {
                shot.blendTime = scripted.blend;
            }
        } else if (scripted.kind == CameraScriptShot::Kind::Fixed) {
            shot.framing = camera.framing;
            shot.mode = CameraMode::Fixed;
            shot.fixedPosition = scripted.position;
            shot.id = scripted.id;
            shot.blendTime = scripted.blend >= 0.0f ? scripted.blend : 0.8f;
        } else {
            zone = target != entt::null ? findCameraZone(scene, focus.position, state.zone) : entt::null;
            shot = cameraShot(scene, camera, zone);
            if (zone == entt::null && state.zone != entt::null) {
                // Saindo de uma zona: volta no tempo da zona que ficou para trás.
                if (const auto* previous = registry.try_get<CameraZoneComponent>(state.zone)) {
                    shot.blendTime = previous->blendTime;
                }
            }
            if (state.releaseBlend >= 0.0f) {
                shot.blendTime = state.releaseBlend; // volta pedida pelo camera.release(mistura)
            }
        }
        state.releaseBlend = -1.0f; // vale só para a troca deste quadro
        state.zone = zone;
        // O alvo renasceu: corte seco, sem viajar pela fase atrás dele.
        const auto* character = target != entt::null ? registry.try_get<CharacterStateComponent>(target) : nullptr;
        if (state.cut || (character && character->respawns != state.targetRespawns)) {
            state.cut = false;
            state.targetRespawns = character ? character->respawns : state.targetRespawns;
            state.rig.reset(shot, camera.follow, focus);
            state.wallDistance = -1.0f; // corte seco: a colisão também recomeça
        } else {
            state.rig.update(shot, camera.follow, focus, dt);
        }

        constrainToWalls(scene, camera, state, focus, target != entt::null, dt);
        state.hasSubject = target != entt::null;
        state.subject = focus.position;

        if (auto* transform = registry.try_get<TransformComponent>(e); transform && scene.parentOf(e) == entt::null) {
            transform->position = state.rig.position();
            transform->rotation = glm::degrees(glm::eulerAngles(state.rig.rotation()));
        }
    }
}

} // namespace izi::systems
