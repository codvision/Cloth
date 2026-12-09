#pragma once

#include "izi/geometry/Aabb.h"

#include <glm/common.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace izi {

// Segmento de `a` a `b` cruza a caixa? (teste das faixas, sem divisão por zero)
inline bool segmentHitsBox(const Aabb& box, const glm::vec3& a, const glm::vec3& b) {
    if (box.empty()) {
        return false;
    }
    const glm::vec3 d = b - a;
    float enter = 0.0f;
    float leave = 1.0f;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(d[axis]) < 1e-8f) {
            if (a[axis] < box.min[axis] || a[axis] > box.max[axis]) {
                return false;
            }
            continue;
        }
        float t0 = (box.min[axis] - a[axis]) / d[axis];
        float t1 = (box.max[axis] - a[axis]) / d[axis];
        if (t0 > t1) {
            std::swap(t0, t1);
        }
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
        if (enter > leave) {
            return false;
        }
    }
    return true;
}

// O objeto de caixa `box` tapa o alvo (pés em `feet`, altura `height`) visto de `eye`?
// Olha três pontos do corpo (canelas, meio, cabeça). Caixas que envolvem o alvo (o próprio
// personagem, o chão em que ele pisa por dentro, uma sala) ou a câmera não contam.
inline bool occludesSubject(const Aabb& box, const glm::vec3& eye, const glm::vec3& feet, float height) {
    const glm::vec3 middle = feet + glm::vec3(0.0f, 0.0f, height * 0.5f);
    if (box.empty() || box.contains(middle) || box.contains(eye)) {
        return false;
    }
    for (const float fraction : {0.2f, 0.55f, 0.9f}) {
        if (segmentHitsBox(box, eye, feet + glm::vec3(0.0f, 0.0f, height * fraction))) {
            return true;
        }
    }
    return false;
}

// Esmaecimento de quem tapa o alvo: 0 = opaco, kOccluderFade = vazado. Entra e sai suave.
inline constexpr float kOccluderFade = 0.7f;
inline float stepOccluderFade(float current, bool occluding, float dt) {
    const float target = occluding ? kOccluderFade : 0.0f;
    const float rate = occluding ? 10.0f : 5.0f; // some rápido, volta sem pressa
    return current + (target - current) * (1.0f - std::exp(-rate * std::max(dt, 0.0f)));
}

} // namespace izi
