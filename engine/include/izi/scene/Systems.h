#pragma once

#include "izi/scene/PlayerInput.h"

namespace izi {
class Scene;
}

// Sistemas: funções que operam sobre os componentes de uma cena.
// Chamados pela Scene na ordem do ciclo de simulação.
namespace izi::systems {

void updateCharacterInput(Scene& scene, float dt, const PlayerInput& input);
void stepCharacters(Scene& scene, float dt);
void updateSideCameras(Scene& scene, float dt);
void updateAnimators(Scene& scene, float dt);

} // namespace izi::systems
