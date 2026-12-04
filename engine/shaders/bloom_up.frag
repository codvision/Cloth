#version 450

// Ampliação do bloom: filtro tenda 3x3, somado (blend aditivo) ao nível maior.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D source;

layout(std140, set = 3, binding = 0) uniform BloomUp {
    vec4 params; // xy: 1/tamanho da fonte, z: raio
} u;

void main() {
    vec2 t = u.params.xy * u.params.z;
    vec3 sum = texture(source, vUv).rgb * 4.0;
    sum += (texture(source, vUv + vec2(-t.x, 0)).rgb + texture(source, vUv + vec2(t.x, 0)).rgb +
            texture(source, vUv + vec2(0, -t.y)).rgb + texture(source, vUv + vec2(0, t.y)).rgb) * 2.0;
    sum += texture(source, vUv + vec2(-t.x, -t.y)).rgb + texture(source, vUv + vec2(t.x, -t.y)).rgb +
           texture(source, vUv + vec2(-t.x, t.y)).rgb + texture(source, vUv + vec2(t.x, t.y)).rgb;
    outColor = vec4(sum / 16.0, 1.0);
}
