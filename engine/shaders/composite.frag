#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Composição final: HDR + bloom, exposição, tonemapping ACES, vinheta e gama.
// A luminância vai no alfa para o FXAA.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D hdr;
layout(set = 2, binding = 1) uniform sampler2D bloom;

layout(std140, set = 3, binding = 0) uniform Composite {
    vec4 params; // x: exposição, y: intensidade do bloom, z: vinheta, w: aspecto
    vec4 extra;  // x: 1/número de níveis do bloom
} u;

void main() {
    vec3 color = texture(hdr, vUv).rgb;
    color = mix(color, texture(bloom, vUv).rgb * u.extra.x, u.params.y);
    color = tonemapACES(color * u.params.x);

    vec2 p = (vUv - 0.5) * vec2(u.params.w, 1.0);
    float vignette = 1.0 - u.params.z * smoothstep(0.35, 1.1, length(p));
    color *= vignette;

    color = pow(color, vec3(1.0 / 2.2));
    outColor = vec4(color, luminance(color));
}
