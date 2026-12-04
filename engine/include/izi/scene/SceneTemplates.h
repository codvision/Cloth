#pragma once

namespace izi {

class Scene;

// Cena mínima jogável: chão, uma plataforma, personagem e câmera.
void buildStarterScene(Scene& scene);

// Cena de demonstração com todas as camadas de profundidade.
void buildDemoScene(Scene& scene);

} // namespace izi
