#include "izi/scene/CameraRig.h"

#include "izi/geometry/Spline.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace izi {

namespace {

constexpr glm::vec3 kUp{0.0f, 0.0f, 1.0f};

// Suavização exponencial independente de framerate.
float damp(float sharpness, float dt) {
    return 1.0f - std::exp(-std::max(sharpness, 0.0f) * dt);
}

float smootherstep(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// Quanto mover `value` para que fique dentro de [-zone, zone].
float outside(float value, float zone) {
    zone = std::max(zone, 0.0f);
    if (value > zone) {
        return value - zone;
    }
    if (value < -zone) {
        return value + zone;
    }
    return 0.0f;
}

glm::quat lookAt(const glm::vec3& eye, const glm::vec3& target, const glm::quat& fallback) {
    const glm::vec3 d = target - eye;
    const float length = glm::length(d);
    if (length < 1e-4f) {
        return fallback;
    }
    return cameraLookRotation(d / length);
}

} // namespace

const char* cameraModeKey(CameraMode mode) {
    switch (mode) {
    case CameraMode::Follow: return "follow";
    case CameraMode::Fixed: return "fixed";
    case CameraMode::Rail: return "rail";
    }
    return "follow";
}

const char* cameraModeLabel(CameraMode mode) {
    switch (mode) {
    case CameraMode::Follow: return "Seguir";
    case CameraMode::Fixed: return "Fixa";
    case CameraMode::Rail: return "Trilho";
    }
    return "Seguir";
}

glm::vec3 cameraForward(float yawDegrees, float pitchDegrees) {
    const float yaw = glm::radians(yawDegrees);
    const float pitch = glm::radians(std::clamp(pitchDegrees, -89.0f, 89.0f));
    return {-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), -std::sin(pitch)};
}

glm::vec3 cameraRight(float yawDegrees) {
    const float yaw = glm::radians(yawDegrees);
    return {std::cos(yaw), std::sin(yaw), 0.0f};
}

glm::quat cameraLookRotation(const glm::vec3& forward) {
    glm::vec3 f = glm::normalize(forward);
    // Olhando quase na vertical: inclina um pouco para o "para cima" continuar valendo.
    if (std::abs(f.z) > 0.999f) {
        f = glm::normalize(glm::vec3(0.0f, 0.045f, f.z > 0.0f ? 1.0f : -1.0f));
    }
    return glm::quatLookAtRH(f, kUp);
}

void CameraRig::reset(const CameraShot& shot, const CameraFollow& follow, const CameraTarget& target) {
    focus_ = target.position;
    anchor_ = target.position;
    lookAhead_ = 0.0f;
    time_ = 0.0f;
    shotId_ = shot.id;
    initialized_ = true;
    shakeTime_ = 0.0f;
    trackRail(shot, follow, 0.0f, true);
    live_ = desiredPose(shot);
    controlYaw_ = shotYaw(shot);
    from_ = live_;
    blend_ = 1.0f;
    compose(follow);
}

void CameraRig::track(const CameraShot& shot, const CameraFollow& follow, const CameraTarget& target, float dt) {
    const CameraFraming& framing = shot.framing;
    const glm::vec3 right = cameraRight(framing.yaw);
    const glm::vec3 ahead{-right.y, right.x, 0.0f}; // horizontal, para dentro da cena
    const glm::vec3 delta = target.position - focus_;

    // Lateral: só sai do lugar quando o alvo deixa a zona morta.
    const float lateral = outside(glm::dot(delta, right), follow.deadZone.x);
    focus_ += right * (lateral * damp(follow.lateralSharpness, dt));

    // Profundidade: sem zona morta (o enquadramento decide quanto a câmera acompanha).
    focus_ += ahead * (glm::dot(delta, ahead) * damp(follow.depthSharpness, dt));

    // Altura: no chão, acompanha o nível do piso (escadas, plataformas); no ar, só se o
    // alvo sair da zona morta, para pulos não sacudirem a tela.
    const float vertical = target.grounded ? delta.z : outside(delta.z, follow.deadZone.y);
    focus_.z += vertical * damp(follow.verticalSharpness, dt);

    // Antecipação: mostra mais do lado para onde o alvo corre.
    const float lateralSpeed = glm::dot(target.velocity, right);
    const float desired = std::clamp(lateralSpeed / 4.0f, -1.0f, 1.0f) * framing.lookAhead;
    lookAhead_ += (desired - lookAhead_) * damp(follow.lookAheadSharpness, dt);
}

// Ângulo horizontal "de projeto" da tomada: para onde ela olha quando o alvo está no
// centro da zona (ou onde a tomada começou).
float CameraRig::shotYaw(const CameraShot& shot) const {
    if (shot.mode == CameraMode::Follow) {
        return shot.framing.yaw;
    }
    const glm::vec3 center = shot.anchor.value_or(focus_);
    glm::vec3 eye = shot.fixedPosition;
    if (shot.mode == CameraMode::Rail) {
        eye = shot.rail.empty() ? center : spline::closest(shot.rail, center).point;
    }
    const glm::vec2 d{center.x - eye.x, center.y - eye.y};
    if (glm::dot(d, d) < 1e-4f) {
        return shot.framing.yaw;
    }
    return glm::degrees(std::atan2(-d.x, d.y));
}

glm::vec3 CameraRig::aimPoint(const CameraFraming& framing) const {
    return focus_ + kUp * framing.aimHeight + cameraRight(framing.yaw) * lookAhead_;
}

// A posição no trilho segue o ponto mais perto da mira. Numa curva fechada esse ponto
// pode pular de um trecho para outro: a câmera desliza até lá em vez de saltar.
void CameraRig::trackRail(const CameraShot& shot, const CameraFollow& follow, float dt, bool snap) {
    if (shot.mode != CameraMode::Rail || shot.rail.empty()) {
        return;
    }
    // Num jogo de lado, o trilho acompanha o alvo pela tela: o que conta é a posição
    // lateral. Profundidade e altura pesam pouco, só para desempatar trilhos que voltam.
    const glm::vec3 right = cameraRight(shot.framing.yaw);
    const glm::vec3 ahead{-right.y, right.x, 0.0f};
    constexpr float kDepthWeight = 0.15f;
    const glm::mat3 metric = glm::transpose(glm::mat3(right, ahead * kDepthWeight, glm::vec3(0, 0, kDepthWeight)));
    const float target = spline::closest(shot.rail, aimPoint(shot.framing), metric).along;
    if (snap) {
        railAlong_ = target;
        return;
    }
    railAlong_ += (target - railAlong_) * damp(std::max(follow.lateralSharpness * 2.0f, 4.0f), dt);
}

void CameraRig::shake(float strength, float duration) {
    strength = std::clamp(strength, 0.0f, 1.0f);
    duration = std::max(duration, 0.05f);
    const float current = shakeTime_ > 0.0f ? shakeStrength_ * (shakeTime_ / shakeDuration_) : 0.0f;
    if (strength >= current) {
        shakeStrength_ = strength;
        shakeDuration_ = duration;
        shakeTime_ = duration;
    }
}

CameraRig::Pose CameraRig::desiredPose(const CameraShot& shot) const {
    const CameraFraming& framing = shot.framing;
    const glm::vec3 right = cameraRight(framing.yaw);
    const glm::vec3 ahead{-right.y, right.x, 0.0f};
    const glm::vec3 forward = cameraForward(framing.yaw, framing.pitch);
    const glm::quat base = cameraLookRotation(forward);
    const glm::vec3 aim = aimPoint(framing);

    Pose pose;
    pose.fov = std::clamp(framing.fov, 5.0f, 120.0f);
    switch (shot.mode) {
    case CameraMode::Follow: {
        // A câmera acompanha só parte da profundidade: andar para dentro da cena afasta o
        // personagem (fica menor) em vez de arrastar o cenário junto.
        const glm::vec3 anchor = shot.anchor.value_or(anchor_);
        const float depth = glm::dot(aim - anchor, ahead);
        const float follow = std::clamp(framing.depthFollow, 0.0f, 1.0f);
        const glm::vec3 framed = aim - ahead * (depth * (1.0f - follow));
        pose.eye = framed - forward * std::max(framing.distance, 0.5f) + right * framing.offset.x +
                   kUp * framing.offset.y;
        const float influence = std::clamp(framing.aimInfluence, 0.0f, 1.0f);
        pose.rotation = glm::slerp(base, lookAt(pose.eye, aim, base), influence);
        break;
    }
    case CameraMode::Fixed:
        pose.eye = shot.fixedPosition;
        pose.rotation = lookAt(pose.eye, aim, base);
        break;
    case CameraMode::Rail:
        pose.eye = shot.rail.empty() ? aim - forward * framing.distance : spline::at(shot.rail, railAlong_);
        pose.rotation = lookAt(pose.eye, aim, base);
        break;
    }
    return pose;
}

void CameraRig::update(const CameraShot& shot, const CameraFollow& follow, const CameraTarget& target, float dt) {
    if (!initialized_) {
        reset(shot, follow, target);
        return;
    }
    dt = std::clamp(dt, 0.0f, 0.1f);
    time_ += dt;

    const bool newShot = shot.id != shotId_;
    if (newShot) {
        // Troca de tomada: parte de onde a tela está agora (mesmo no meio de outra mistura).
        from_ = {outEye_, outRotation_, outFov_};
        shotId_ = shot.id;
        blendTime_ = shot.blendTime;
        blend_ = shot.blendTime > 0.0f ? 0.0f : 1.0f;
        if (shot.mode != CameraMode::Follow) {
            lookAhead_ *= 0.5f;
        }
        controlYaw_ = shotYaw(shot);
    }

    track(shot, follow, target, dt);
    trackRail(shot, follow, dt, newShot);
    if (shakeTime_ > 0.0f) {
        shakeTime_ = std::max(shakeTime_ - dt, 0.0f);
    }
    const Pose desired = desiredPose(shot);
    // Posição já vem do foco suavizado; a rotação ganha mais uma suavização (sem trancos
    // quando a mira muda de lado).
    live_.eye = desired.eye;
    live_.rotation = glm::slerp(live_.rotation, desired.rotation, damp(follow.rotationSharpness, dt));
    live_.fov = desired.fov;
    if (blend_ < 1.0f) {
        blend_ = std::min(blend_ + dt / std::max(blendTime_, 1e-3f), 1.0f);
    }
    compose(follow);
}

void CameraRig::compose(const CameraFollow& follow) {
    const float t = smootherstep(blend_);
    outEye_ = glm::mix(from_.eye, live_.eye, t);
    outRotation_ = glm::normalize(glm::slerp(from_.rotation, live_.rotation, t));
    outFov_ = glm::mix(from_.fov, live_.fov, t);

    // Câmera na mão: senoides em frequências que não se repetem juntas, bem lentas.
    if (follow.handheld > 0.0f) {
        const float w = glm::two_pi<float>() * std::max(follow.handheldSpeed, 0.0f) * time_;
        const float amount = glm::radians(follow.handheld);
        const float yaw = amount * (0.6f * std::sin(w) + 0.4f * std::sin(w * 2.31f + 1.7f));
        const float pitch = amount * 0.7f * (0.55f * std::sin(w * 1.37f + 0.6f) + 0.45f * std::sin(w * 3.07f + 2.9f));
        outRotation_ = glm::angleAxis(yaw, kUp) * outRotation_ * glm::angleAxis(pitch, glm::vec3(1, 0, 0));
    }
    // Tremor de impacto: rápido e forte no começo, sumindo com o quadrado do tempo.
    if (shakeTime_ > 0.0f && shakeDuration_ > 0.0f) {
        const float fade = shakeTime_ / shakeDuration_;
        const float amount = shakeStrength_ * fade * fade;
        const float w = glm::two_pi<float>() * time_;
        const float yaw = glm::radians(2.5f) * amount * (std::sin(w * 23.0f) * 0.6f + std::sin(w * 37.0f + 1.3f) * 0.4f);
        const float pitch = glm::radians(2.0f) * amount * (std::sin(w * 29.0f + 0.7f) * 0.6f + std::sin(w * 41.0f + 2.1f) * 0.4f);
        const float roll = glm::radians(1.5f) * amount * std::sin(w * 19.0f + 0.4f);
        outRotation_ = outRotation_ * glm::angleAxis(yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(pitch, glm::vec3(1, 0, 0)) *
                       glm::angleAxis(roll, glm::vec3(0, 0, 1));
        outEye_ += outRotation_ * glm::vec3(std::sin(w * 31.0f), std::sin(w * 27.0f + 1.1f), 0.0f) * (0.06f * amount);
    }
    if (follow.roll != 0.0f) {
        outRotation_ = outRotation_ * glm::angleAxis(glm::radians(follow.roll), glm::vec3(0, 0, -1));
    }
    nearZ_ = std::max(follow.nearZ, 0.01f);
    farZ_ = std::max(follow.farZ, nearZ_ + 1.0f);
}

CameraData CameraRig::data() const {
    CameraData camera;
    camera.view = glm::inverse(glm::translate(glm::mat4(1.0f), outEye_) * glm::mat4_cast(outRotation_));
    camera.position = outEye_;
    camera.fovYRadians = glm::radians(outFov_);
    camera.nearZ = nearZ_;
    camera.farZ = farZ_;
    return camera;
}

float CameraRig::yaw() const {
    const glm::vec3 forward = outRotation_ * glm::vec3(0.0f, 0.0f, -1.0f);
    if (forward.x * forward.x + forward.y * forward.y < 1e-6f) {
        return 0.0f;
    }
    return glm::degrees(std::atan2(-forward.x, forward.y));
}

} // namespace izi
