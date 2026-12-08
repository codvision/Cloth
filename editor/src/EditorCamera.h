#pragma once

#include <izi/scene/CameraData.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace izi::editor {

// Câmera livre do editor: gira ao redor de um ponto, move no plano da tela, aproxima e
// voa com o teclado (WASD). Z para cima. A vista padrão é lateral: da frente da cena
// (-Y), olhando para +Y.
class EditorCamera {
public:
    static constexpr float kSideViewDistance = 16.0f;

    EditorCamera();

    void resetToSideView(const glm::vec3& target = {0.0f, 0.0f, 2.0f}, bool animate = true);
    void orbit(glm::vec2 deltaPixels);
    // Gira a câmera em volta de `pivot` (o objeto selecionado) sem mudar o enquadramento
    // de repente: a câmera e o centro da vista giram juntos ao redor dele.
    void orbitAround(glm::vec2 deltaPixels, const glm::vec3& pivot);
    void pan(glm::vec2 deltaPixels, float viewportHeight);
    void zoom(float wheelSteps);
    // Voo pelo teclado. `input`: x = direita, y = frente (para onde a vista olha), z = cima
    // (no mundo). Chame a cada quadro, também com zero: a velocidade acelera e freia suave.
    void fly(const glm::vec3& input, bool fast, float dt);
    // Gira a vista sem sair do lugar (botão direito enquanto voa).
    void look(glm::vec2 deltaPixels);
    // Velocidade do voo: a roda do mouse com o botão direito apertado muda o multiplicador.
    void scaleFlySpeed(float wheelSteps);
    float flySpeed() const; // m/s, sem o Shift
    bool flying() const;
    void focus(const glm::vec3& point, float radius); // anima até enquadrar
    void update(float dt);

    CameraData data() const;
    glm::mat4 view() const;
    glm::mat4 gizmoProjection(float aspect) const; // convenção OpenGL, usada pelo ImGuizmo
    glm::vec3 position() const;
    const glm::vec3& target() const { return target_; }

private:
    glm::vec3 offsetDirection() const;

    glm::vec3 target_{0.0f, 0.0f, 2.0f};
    float distance_ = kSideViewDistance;
    float yawDegrees_ = 0.0f;   // 0 = vista lateral (câmera em -Y)
    float pitchDegrees_ = 6.0f; // positivo = câmera acima do alvo
    float fovDegrees_ = 40.0f;

    glm::vec3 flyVelocity_{0.0f};
    float flyMultiplier_ = 1.0f;

    bool animating_ = false;
    glm::vec3 targetGoal_{0.0f};
    float distanceGoal_ = 0.0f;
};

} // namespace izi::editor
