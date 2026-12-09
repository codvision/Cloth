#pragma once

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

namespace izi {

// Tudo o que o renderer precisa saber sobre uma câmera.
struct CameraData {
    glm::mat4 view{1.0f};
    glm::vec3 position{0.0f};
    float fovYRadians = 0.66f;
    float nearZ = 0.1f;
    float farZ = 400.0f;

    // Câmera de jogo: quem ela segue. O renderer esmaece o que fica na frente do alvo.
    bool hasSubject = false;
    glm::vec3 subject{0.0f};   // pés do alvo
    float subjectHeight = 1.7f;
    bool fadeOccluders = false;

    glm::mat4 projection(float aspect) const {
        return glm::perspective(fovYRadians, aspect, nearZ, farZ);
    }
};

} // namespace izi
