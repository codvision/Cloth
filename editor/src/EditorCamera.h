#pragma once

#include <izi/scene/CameraData.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace izi::editor {

// Câmera livre do editor: gira ao redor de um ponto, move no plano da tela e aproxima.
// Z para cima. A vista padrão é lateral: da frente da cena (-Y), olhando para +Y.
class EditorCamera {
public:
    static constexpr float kSideViewDistance = 16.0f;

    EditorCamera();

    void resetToSideView(const glm::vec3& target = {0.0f, 0.0f, 2.0f}, bool animate = true);
    void orbit(glm::vec2 deltaPixels);
    void pan(glm::vec2 deltaPixels, float viewportHeight);
    void zoom(float wheelSteps);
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

    bool animating_ = false;
    glm::vec3 targetGoal_{0.0f};
    float distanceGoal_ = 0.0f;
};

} // namespace izi::editor
