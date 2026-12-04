#pragma once

#include "cloth/render/Camera.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace cloth {

struct SideCameraSettings {
    float planeZ = 0.0f;              // z do plano de jogo
    float distance = 14.0f;           // distância da câmera até o plano
    float height = 2.0f;              // altura da câmera acima do alvo
    float lookAtHeight = 1.0f;        // para onde ela mira, acima do alvo
    float lookAhead = 2.5f;           // quanto ela antecipa na direção do movimento
    float followSharpness = 5.0f;     // resposta horizontal (1/s), maior = mais rígida
    float verticalSharpness = 3.0f;   // resposta vertical; menor evita tremer nos pulos
    float lookAheadSharpness = 1.5f;
    float fovYDegrees = 38.0f;
    float nearZ = 0.1f;
    float farZ = 400.0f;
};

// Câmera lateral que segue um alvo no plano de jogo com suavização e antecipação.
class SideCamera {
public:
    explicit SideCamera(SideCameraSettings settings = {});

    void snapTo(const glm::vec3& target);
    void update(const glm::vec3& target, const glm::vec3& velocity, float dt);

    CameraData data() const;
    SideCameraSettings& settings() { return settings_; }

private:
    SideCameraSettings settings_;
    glm::vec2 focus_{0.0f};
    float lookAheadOffset_ = 0.0f;
    float facing_ = 1.0f;
};

} // namespace cloth
