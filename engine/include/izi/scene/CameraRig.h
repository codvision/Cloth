#pragma once

#include "izi/scene/CameraData.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <optional>
#include <vector>

namespace izi {

// Como a câmera escolhe a posição. Seguir: acompanha o alvo com o enquadramento.
// Fixa: parada num ponto, só gira para olhar o alvo. Trilho: corre numa curva (dolly),
// no ponto mais perto do alvo, olhando para ele.
enum class CameraMode : std::uint8_t { Follow, Fixed, Rail };
const char* cameraModeKey(CameraMode mode);   // "follow", "fixed", "rail"
const char* cameraModeLabel(CameraMode mode); // "Seguir", "Fixa", "Trilho"

// Enquadramento (composição) de uma tomada. A câmera olha para o "foco": o alvo com a
// antecipação e a zona morta aplicadas, `aimHeight` acima dos pés.
//
// Ângulos no padrão Z-para-cima: yaw 0 olha para +Y (para dentro da cena), com +X à
// direita da tela; yaw 90 olha para -X. Pitch positivo olha para baixo.
struct CameraFraming {
    float distance = 8.5f;     // m da câmera até o foco
    float yaw = 0.0f;          // graus em Z
    float pitch = 10.0f;       // graus para baixo
    float fov = 40.0f;         // campo de visão vertical, graus
    float aimHeight = 1.0f;    // m acima dos pés do alvo
    glm::vec2 offset{0.0f};    // m: desloca o alvo na tela (regra dos terços); +x = alvo para a esquerda
    float depthFollow = 0.6f;  // 0..1: quanto a câmera acompanha o alvo em profundidade
    float aimInfluence = 0.3f; // 0..1: quanto gira para mirar o alvo (0 = ângulo fixo)
    float lookAhead = 1.5f;    // m à frente do movimento lateral
};

// Como a câmera reage ao alvo (vale para todas as tomadas).
struct CameraFollow {
    glm::vec2 deadZone{0.8f, 0.7f}; // m (lateral, altura) em que o alvo anda sem a câmera mexer
    float lateralSharpness = 3.0f;  // 1/s: maior = mais rígida
    float verticalSharpness = 1.8f;
    float depthSharpness = 1.5f;
    float rotationSharpness = 4.0f;
    float lookAheadSharpness = 1.0f;
    float handheld = 0.3f;          // graus de balanço de câmera na mão (0 = parada)
    float handheldSpeed = 0.3f;     // ciclos por segundo
    float roll = 0.0f;              // graus: inclinação (ângulo holandês)
    float nearZ = 0.1f;
    float farZ = 500.0f;
    bool avoidWalls = true;    // não entra no cenário: chega mais perto do alvo
    float wallRadius = 0.3f;   // m: folga entre a lente e a parede
    bool fadeOccluders = true; // o que fica entre a câmera e o alvo esmaece
};

// Tomada atual: modo, enquadramento e pontos já no espaço do mundo.
struct CameraShot {
    std::uint64_t id = 0;   // muda = outra tomada (mistura com blendTime)
    CameraMode mode = CameraMode::Follow;
    CameraFraming framing;
    float blendTime = 1.2f; // segundos para chegar a esta tomada
    std::optional<glm::vec3> anchor; // profundidade de referência (centro da zona); sem = início
    glm::vec3 fixedPosition{0.0f};
    std::vector<glm::vec3> rail; // trilho já amostrado (linha quebrada no mundo)
};

// O que a câmera sabe do alvo a cada quadro.
struct CameraTarget {
    glm::vec3 position{0.0f}; // pés
    glm::vec3 velocity{0.0f};
    bool grounded = true;     // no ar, a altura só sai da zona morta (pulos não balançam a tela)
};

// Base de uma câmera com yaw/pitch (graus) no padrão Z-para-cima.
glm::vec3 cameraForward(float yawDegrees, float pitchDegrees);
glm::vec3 cameraRight(float yawDegrees); // horizontal
glm::quat cameraLookRotation(const glm::vec3& forward); // -Z local olha para `forward`, +Y local para cima

// Câmera cinematográfica: segue o alvo com zona morta, antecipação lateral e
// profundidade parcial (o personagem fica menor ao entrar na cena), mira suave, balanço
// de mão e mistura entre tomadas. Não depende da Scene: testável sozinha.
class CameraRig {
public:
    // Posiciona sem suavizar (início do jogo, prévia no editor, renascer).
    void reset(const CameraShot& shot, const CameraFollow& follow, const CameraTarget& target);
    void update(const CameraShot& shot, const CameraFollow& follow, const CameraTarget& target, float dt);

    CameraData data() const;
    // Troca a posição da lente deste quadro (colisão com o cenário). A próxima update()
    // recalcula a partir da tomada: o ajuste não se acumula.
    void constrainEye(const glm::vec3& eye) { outEye_ = eye; }
    glm::vec3 position() const { return outEye_; }
    glm::quat rotation() const { return outRotation_; }
    glm::vec3 focus() const { return focus_; }
    // Direção horizontal para onde a lente olha agora (graus, 0 = +Y).
    float yaw() const;
    // Base da entrada do jogador (graus): o ângulo planejado da tomada, estável enquanto
    // ela dura. Numa câmera fixa ou de trilho a lente gira para seguir o alvo; se o
    // controle girasse junto, "esquerda" mudaria de rumo no meio da corrida.
    float controlYaw() const { return controlYaw_; }
    bool blending() const { return blend_ < 1.0f; }
    std::uint64_t shotId() const { return shotId_; }
    float railAlong() const { return railAlong_; } // m desde o começo do trilho

    // Tremor de impacto (explosão, pancada): `strength` 0..1, some em `duration` segundos.
    // Somar tremores mantém o mais forte.
    void shake(float strength, float duration);

private:
    struct Pose {
        glm::vec3 eye{0.0f};
        glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        float fov = 40.0f;
    };
    void track(const CameraShot& shot, const CameraFollow& follow, const CameraTarget& target, float dt);
    Pose desiredPose(const CameraShot& shot) const;
    void compose(const CameraFollow& follow);
    float shotYaw(const CameraShot& shot) const;
    glm::vec3 aimPoint(const CameraFraming& framing) const;
    void trackRail(const CameraShot& shot, const CameraFollow& follow, float dt, bool snap);

    bool initialized_ = false;
    glm::vec3 focus_{0.0f};   // ponto dos pés seguido (com zona morta e suavização)
    glm::vec3 anchor_{0.0f};  // profundidade de referência sem zona
    float lookAhead_ = 0.0f;
    Pose live_;               // pose da tomada atual (suavizada)
    Pose from_;               // de onde a mistura parte
    float blend_ = 1.0f;      // 0..1
    float blendTime_ = 1.0f;
    std::uint64_t shotId_ = 0;
    float controlYaw_ = 0.0f;
    float time_ = 0.0f;
    glm::vec3 outEye_{0.0f};
    glm::quat outRotation_{1.0f, 0.0f, 0.0f, 0.0f};
    float outFov_ = 40.0f;
    float nearZ_ = 0.1f;
    float farZ_ = 500.0f;
    float railAlong_ = 0.0f;
    float shakeStrength_ = 0.0f;
    float shakeTime_ = 0.0f;     // s restantes
    float shakeDuration_ = 0.0f;
};

} // namespace izi
