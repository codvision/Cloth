#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Céu: gradiente do horizonte (cor da névoa) ao zênite, brilho e disco do sol; ou um
// panorama equirretangular (centro para +Y, topo para +Z), igual ao ibl::panoramaUv.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outVelocity; // o TAA reprojeta o céu pela câmera

layout(set = 2, binding = 0) uniform sampler2D panorama;

layout(std140, set = 3, binding = 0) uniform SkyUniforms {
    mat4 inverseViewProj;
    vec4 cameraPosition;
    vec4 zenithColor;
    vec4 horizonColor;   // w: brilho da névoa na direção do sol
    vec4 sunDirection;   // xyz: direção em que a luz viaja
    vec4 sunColor;       // rgb * intensidade
    vec4 image;          // x: panorama ligado, y: rotação (rad), z: intensidade, w: desfoque (prof. de campo)
} s;

void main() {
    outVelocity = vec4(0.0);
    vec2 ndc = vec2(vUv.x * 2.0 - 1.0, 1.0 - vUv.y * 2.0);
    vec4 far = s.inverseViewProj * vec4(ndc, 1.0, 1.0);
    vec3 dir = normalize(far.xyz / far.w - s.cameraPosition.xyz);
    vec3 towardSun = normalize(-s.sunDirection.xyz);

    if (s.image.x > 0.5) {
        float u = fract(0.5 + (atan(dir.x, dir.y) - s.image.y) / (2.0 * PI));
        float v = acos(clamp(dir.z, -1.0, 1.0)) / PI;
        outColor = vec4(textureLod(panorama, vec2(u, v), 0.0).rgb * s.image.z, s.image.w);
        return;
    }

    float up = max(dir.z, 0.0); // Z para cima
    vec3 color = mix(s.horizonColor.rgb, s.zenithColor.rgb, pow(up, 0.55));
    if (dir.z < 0.0) {
        color = s.horizonColor.rgb * mix(1.0, 0.85, min(-dir.z * 4.0, 1.0));
    }
    color = atmosphereColor(dir, color, towardSun, s.sunColor.rgb, s.horizonColor.w);

    float sunDot = dot(dir, towardSun);
    float disk = smoothstep(0.99955, 0.99975, sunDot);
    color += s.sunColor.rgb * disk * 12.0;

    outColor = vec4(color, s.image.w);
}
