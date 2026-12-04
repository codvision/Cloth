#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/scene/Systems.h"

namespace izi::systems {

void updateSideCameras(Scene& scene, float dt) {
    auto& registry = scene.registry();
    for (auto [e, camera, state] :
         registry.view<SideCameraComponent, SideCameraStateComponent>().each()) {
        state.camera.settings() = camera.settings; // ajustes no inspetor valem na hora

        const entt::entity target = scene.handleOf(camera.target);
        if (target == entt::null) {
            continue;
        }
        glm::vec3 velocity{0.0f};
        if (const auto* character = registry.try_get<CharacterStateComponent>(target)) {
            velocity = character->velocity;
        }
        state.camera.update(scene.worldPosition(target), velocity, dt);

        if (auto* transform = registry.try_get<TransformComponent>(e)) {
            transform->position = state.camera.data().position;
        }
    }
}

} // namespace izi::systems
