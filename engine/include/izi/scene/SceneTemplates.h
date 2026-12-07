#pragma once

namespace izi {

class Scene;

// Cena mínima jogável: chão, uma plataforma, personagem e câmera.
void buildStarterScene(Scene& scene);

// Cena de demonstração: camadas de profundidade, física 3D e zonas de câmera.
void buildDemoScene(Scene& scene);

} // namespace izi
