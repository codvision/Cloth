#pragma once

#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>

namespace izi {

// Iluminação e atmosfera de uma cena. Cores em espaço linear.
struct Environment {
    float sunAzimuthDegrees = 48.0f;   // 0 = luz vindo da câmera (+Z), 90 = vindo da direita (+X)
    float sunElevationDegrees = 53.0f; // altura do sol acima do horizonte
    glm::vec3 sunColor{1.0f, 0.9f, 0.76f};
    float sunIntensity = 2.1f;

    glm::vec3 skyColor{0.67f, 0.79f, 1.0f}; // luz ambiente vinda de cima
    float skyIntensity = 0.24f;
    glm::vec3 groundColor{1.0f, 0.9f, 0.8f}; // luz refletida pelo chão
    float groundIntensity = 0.05f;

    glm::vec3 fogColor{0.30f, 0.34f, 0.40f};
    float fogDensity = 0.03f; // névoa por distância: separa visualmente as camadas
    float fogStart = 10.0f;   // distância da câmera onde a névoa começa

    float exposure = 1.0f;

    // Direção em que a luz do sol viaja (normalizada).
    glm::vec3 sunDirection() const {
        const float az = glm::radians(sunAzimuthDegrees);
        const float el = glm::radians(sunElevationDegrees);
        const glm::vec3 towardSun{std::cos(el) * std::sin(az), std::sin(el),
                                  std::cos(el) * std::cos(az)};
        return -towardSun;
    }
};

} // namespace izi
