#pragma once

#include "izi/scene/CameraData.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace izi {

struct SideCameraSettings {
    float distance = 14.0f;           // distância até o plano de jogo
    float height = 2.0f;              // altura da câmera acima do alvo
    float lookAtHeight = 1.0f;        // ponto mirado, acima do alvo
    float lookAhead = 2.5f;           // antecipação na direção do movimento
    float followSharpness = 5.0f;     // resposta horizontal (1/s); maior = mais rígida
    float verticalSharpness = 3.0f;   // resposta vertical; menor evita tremer nos pulos
    float lookAheadSharpness = 1.5f;
    float fovYDegrees = 38.0f;
    float nearZ = 0.1f;
    float farZ = 400.0f;
};

// Câmera lateral que segue um alvo com suavização e antecipação.
class SideCamera {
public:
    explicit SideCamera(SideCameraSettings settings = {}, float planeZ = 0.0f);

    void snapTo(const glm::vec3& target);
    void update(const glm::vec3& target, const glm::vec3& velocity, float dt);

    CameraData data() const;

    SideCameraSettings& settings() { return settings_; }
    const SideCameraSettings& settings() const { return settings_; }

private:
    SideCameraSettings settings_;
    float planeZ_ = 0.0f;
    glm::vec2 focus_{0.0f};
    float lookAheadOffset_ = 0.0f;
    float facing_ = 1.0f;
};

} // namespace izi
