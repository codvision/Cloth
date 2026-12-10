#include "izi/geometry/Spline.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace izi::spline {

glm::vec3 catmullRom(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, float t) {
    // Barry-Goldman com nós centrípetos (alfa 0,5): t_i+1 = t_i + |p_i+1 - p_i|^0,5.
    const auto knot = [](const glm::vec3& a, const glm::vec3& b) {
        return std::max(std::sqrt(glm::length(b - a)), 1e-4f);
    };
    const float t0 = 0.0f;
    const float t1 = t0 + knot(p0, p1);
    const float t2 = t1 + knot(p1, p2);
    const float t3 = t2 + knot(p2, p3);
    const float u = t1 + (t2 - t1) * std::clamp(t, 0.0f, 1.0f);
    const glm::vec3 a1 = p0 * ((t1 - u) / (t1 - t0)) + p1 * ((u - t0) / (t1 - t0));
    const glm::vec3 a2 = p1 * ((t2 - u) / (t2 - t1)) + p2 * ((u - t1) / (t2 - t1));
    const glm::vec3 a3 = p2 * ((t3 - u) / (t3 - t2)) + p3 * ((u - t2) / (t3 - t2));
    const glm::vec3 b1 = a1 * ((t2 - u) / (t2 - t0)) + a2 * ((u - t0) / (t2 - t0));
    const glm::vec3 b2 = a2 * ((t3 - u) / (t3 - t1)) + a3 * ((u - t1) / (t3 - t1));
    return b1 * ((t2 - u) / (t2 - t1)) + b2 * ((u - t1) / (t2 - t1));
}

std::vector<glm::vec3> sample(const std::vector<glm::vec3>& points, int perSpan) {
    if (points.empty()) {
        return {};
    }
    if (points.size() == 1) {
        return {points.front()};
    }
    perSpan = std::max(perSpan, 1);
    std::vector<glm::vec3> out;
    out.reserve((points.size() - 1) * static_cast<std::size_t>(perSpan) + 1);
    const std::size_t last = points.size() - 1;
    for (std::size_t i = 0; i < last; ++i) {
        const glm::vec3& p1 = points[i];
        const glm::vec3& p2 = points[i + 1];
        // Nas pontas, um ponto fantasma espelhado mantém a curva reta ao chegar no fim.
        const glm::vec3 p0 = i > 0 ? points[i - 1] : p1 * 2.0f - p2;
        const glm::vec3 p3 = i + 2 <= last ? points[i + 2] : p2 * 2.0f - p1;
        for (int s = 0; s < perSpan; ++s) {
            out.push_back(catmullRom(p0, p1, p2, p3, static_cast<float>(s) / static_cast<float>(perSpan)));
        }
    }
    out.push_back(points.back());
    return out;
}

float length(const std::vector<glm::vec3>& polyline) {
    float total = 0.0f;
    for (std::size_t i = 1; i < polyline.size(); ++i) {
        total += glm::length(polyline[i] - polyline[i - 1]);
    }
    return total;
}

Closest closest(const std::vector<glm::vec3>& polyline, const glm::vec3& p) {
    return closest(polyline, p, glm::mat3(1.0f));
}

Closest closest(const std::vector<glm::vec3>& polyline, const glm::vec3& p, const glm::mat3& metric) {
    const auto measure = [&](const glm::vec3& v) {
        const glm::vec3 m = metric * v;
        return glm::dot(m, m);
    };
    Closest best;
    if (polyline.empty()) {
        best.point = p;
        return best;
    }
    best.point = polyline.front();
    float bestDistance = measure(p - best.point);
    float walked = 0.0f;
    for (std::size_t i = 1; i < polyline.size(); ++i) {
        const glm::vec3 a = polyline[i - 1];
        const glm::vec3 segment = polyline[i] - a;
        const float segmentLength = glm::length(segment);
        // O mais perto no espaço medido por `metric` (m·(a + s·t - p) mínimo em t).
        const glm::vec3 ms = metric * segment;
        const float lengthSq = glm::dot(ms, ms);
        const float t = lengthSq > 1e-12f ? std::clamp(glm::dot(metric * (p - a), ms) / lengthSq, 0.0f, 1.0f) : 0.0f;
        const glm::vec3 candidate = a + segment * t;
        const float distance = measure(p - candidate);
        if (distance < bestDistance) {
            bestDistance = distance;
            best.point = candidate;
            best.along = walked + segmentLength * t;
        }
        walked += segmentLength;
    }
    return best;
}

glm::vec3 at(const std::vector<glm::vec3>& polyline, float along) {
    if (polyline.empty()) {
        return glm::vec3(0.0f);
    }
    if (along <= 0.0f) {
        return polyline.front();
    }
    for (std::size_t i = 1; i < polyline.size(); ++i) {
        const float segmentLength = glm::length(polyline[i] - polyline[i - 1]);
        if (along <= segmentLength) {
            return segmentLength > 1e-6f ? glm::mix(polyline[i - 1], polyline[i], along / segmentLength) : polyline[i];
        }
        along -= segmentLength;
    }
    return polyline.back();
}

} // namespace izi::spline
