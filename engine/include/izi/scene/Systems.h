#pragma once

#include "izi/scene/CameraRig.h"
#include "izi/scene/PlayerInput.h"

#include <entt/entity/entity.hpp>
#include <glm/vec3.hpp>

namespace izi {
class Scene;
struct CameraComponent;
}

// Sistemas: funções que operam sobre os componentes de uma cena.
// Chamados pela Scene na ordem do ciclo de simulação.
namespace izi::systems {

void updateCharacterInput(Scene& scene, float dt, const PlayerInput& input);
void stepCharacters(Scene& scene, float dt);
void updateCameras(Scene& scene, float dt);
void updateAnimators(Scene& scene, float dt);
// Depois da física: quem está dentro de cada gatilho (TriggerStateComponent).
void updateTriggers(Scene& scene);

// Câmera cinematográfica (usadas também pela prévia do editor).
// Zona de câmera que contém `point` (entt::null = nenhuma). A zona atual ganha uma
// pequena folga para a câmera não ficar trocando na borda.
entt::entity findCameraZone(const Scene& scene, const glm::vec3& point, entt::entity current = entt::null);
// Tomada para a câmera: a da zona, ou o enquadramento da própria câmera.
CameraShot cameraShot(const Scene& scene, const CameraComponent& camera, entt::entity zone);
CameraTarget cameraTarget(const Scene& scene, entt::entity target);

} // namespace izi::systems
