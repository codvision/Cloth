#version 450

// FXAA (versão compacta da 3.11 de Timothy Lottes). Lê a luminância do alfa.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D source;

layout(std140, set = 3, binding = 0) uniform Fxaa {
    vec4 params; // xy: 1/tamanho
} u;

const float EDGE_MIN = 1.0 / 24.0;
const float EDGE_MAX = 1.0 / 8.0;
const float SPAN_MAX = 8.0;
const float REDUCE_MUL = 1.0 / 8.0;
const float REDUCE_MIN = 1.0 / 128.0;

void main() {
    vec2 t = u.params.xy;
    vec4 center = texture(source, vUv);
    float lM = center.a;
    float lNW = texture(source, vUv + vec2(-1, -1) * t).a;
    float lNE = texture(source, vUv + vec2(1, -1) * t).a;
    float lSW = texture(source, vUv + vec2(-1, 1) * t).a;
    float lSE = texture(source, vUv + vec2(1, 1) * t).a;

    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    if (lMax - lMin < max(EDGE_MIN, lMax * EDGE_MAX)) {
        outColor = vec4(center.rgb, 1.0);
        return;
    }

    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float reduce = max((lNW + lNE + lSW + lSE) * 0.25 * REDUCE_MUL, REDUCE_MIN);
    float scale = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * scale, vec2(-SPAN_MAX), vec2(SPAN_MAX)) * t;

    vec3 a = 0.5 * (texture(source, vUv + dir * (1.0 / 3.0 - 0.5)).rgb +
                    texture(source, vUv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(source, vUv + dir * -0.5).rgb +
                               texture(source, vUv + dir * 0.5).rgb);
    float lB = dot(b, vec3(0.299, 0.587, 0.114));
    outColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);
}
