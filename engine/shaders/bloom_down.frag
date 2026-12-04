#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Redução do bloom: filtro de 13 amostras (Jimenez, "Next Generation Post Processing in
// Call of Duty: Advanced Warfare"). No primeiro nível, a média de Karis evita pontos piscando.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D source;

layout(std140, set = 3, binding = 0) uniform BloomDown {
    vec4 params; // xy: 1/tamanho da fonte, z: 1 no primeiro nível
} u;

vec3 tap(vec2 offset) {
    return texture(source, vUv + offset * u.params.xy).rgb;
}

float karis(vec3 c) {
    return 1.0 / (1.0 + luminance(c));
}

void main() {
    vec3 a = tap(vec2(-2, -2)), b = tap(vec2(0, -2)), c = tap(vec2(2, -2));
    vec3 d = tap(vec2(-2, 0)), e = tap(vec2(0, 0)), f = tap(vec2(2, 0));
    vec3 g = tap(vec2(-2, 2)), h = tap(vec2(0, 2)), i = tap(vec2(2, 2));
    vec3 j = tap(vec2(-1, -1)), k = tap(vec2(1, -1));
    vec3 l = tap(vec2(-1, 1)), m = tap(vec2(1, 1));

    vec3 result;
    if (u.params.z > 0.5) {
        vec3 g0 = (a + b + d + e) * 0.25, g1 = (b + c + e + f) * 0.25;
        vec3 g2 = (d + e + g + h) * 0.25, g3 = (e + f + h + i) * 0.25;
        vec3 g4 = (j + k + l + m) * 0.25;
        float w0 = karis(g0), w1 = karis(g1), w2 = karis(g2), w3 = karis(g3), w4 = karis(g4);
        result = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4 * 4.0) /
                 (w0 + w1 + w2 + w3 + w4 * 4.0);
    } else {
        result = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 +
                 (j + k + l + m) * 0.125;
    }
    outColor = vec4(max(result, vec3(0.0)), 1.0);
}
