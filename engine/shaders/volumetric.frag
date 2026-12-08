#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "lights.glsl"

// Névoa volumétrica (meia resolução). Marcha da câmera até o objeto do pixel somando a
// luz que a névoa espalha em direção ao olho: sol (com a sombra dele), luzes locais (com
// as sombras do atlas) e um pouco de luz ambiente. As sombras cortam a luz dentro da
// névoa e formam os feixes. Saída: rgb = luz espalhada, a = transmitância (quanto do
// objeto atrás ainda aparece).

#define MAX_POINT_LIGHTS 16 // igual a SceneRenderer::kMaxPointLights
#define MAX_SHADOW_TILES 64 // igual a shadows::kMaxTiles

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D sceneDepth;
layout(set = 2, binding = 1) uniform sampler2DShadow sunShadowMap;
layout(set = 2, binding = 2) uniform sampler2DShadow localShadowAtlas;

layout(std140, set = 3, binding = 0) uniform VolumeUniforms {
    mat4 inverseViewProj;
    mat4 lightViewProj;
    vec4 cameraPosition;    // w: distância máxima da marcha
    vec4 sunDirection;      // xyz: direção em que a luz viaja, w: sombra do sol ligada
    vec4 sunColor;          // rgb: cor * intensidade, w: anisotropia (g)
    vec4 ambient;           // rgb: luz ambiente espalhada, w: intensidade geral
    vec4 medium;            // x: densidade, y: queda por metro de altura, z: altura da base, w: passos
    vec4 localShadowParams; // x: ladrilhos por linha, y: 1/tamanho do atlas
    vec4 pointLightCount;
    vec4 pointPositionRange[MAX_POINT_LIGHTS];
    vec4 pointRadiance[MAX_POINT_LIGHTS];
    vec4 pointSpot[MAX_POINT_LIGHTS];
    vec4 pointShadow[MAX_POINT_LIGHTS];
    mat4 shadowTiles[MAX_SHADOW_TILES];
} u;

// Henyey-Greenstein: g > 0 espalha para a frente (feixes fortes olhando contra a luz).
float phaseHG(float cosTheta, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4), 1.5));
}

// Névoa mais densa embaixo, rareando com a altura.
float density(vec3 p) {
    return u.medium.x * exp(-max(p.z - u.medium.z, 0.0) * u.medium.y);
}

float sunVisibility(vec3 p) {
    if (u.sunDirection.w < 0.5) {
        return 1.0;
    }
    vec4 clip = u.lightViewProj * vec4(p, 1.0);
    vec3 s = clip.xyz / clip.w;
    vec2 uv = vec2(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5);
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || s.z > 1.0) {
        return 1.0;
    }
    return texture(sunShadowMap, vec3(uv, s.z));
}

float localVisibility(int i, vec3 p) {
    int first = int(u.pointShadow[i].x);
    if (first < 0) {
        return 1.0;
    }
    int tile = shadowTile(first, u.pointSpot[i].w < -1.5, p - u.pointPositionRange[i].xyz);
    vec2 uv;
    vec2 lo;
    vec2 hi;
    float depth;
    if (!atlasPosition(u.shadowTiles[tile], tile, p, u.localShadowParams.x, u.localShadowParams.y, uv, lo, hi,
                       depth)) {
        return 1.0;
    }
    return texture(localShadowAtlas, vec3(clamp(uv, lo, hi), depth));
}

void main() {
    float d = texture(sceneDepth, vUv).r;
    vec4 world = u.inverseViewProj * vec4(vUv.x * 2.0 - 1.0, 1.0 - vUv.y * 2.0, d, 1.0);
    vec3 origin = u.cameraPosition.xyz;
    vec3 toPoint = world.xyz / world.w - origin;
    float sceneDistance = length(toPoint);
    vec3 rd = toPoint / max(sceneDistance, 1e-4);
    float maxDistance = u.cameraPosition.w;
    float distance = d >= 1.0 ? maxDistance : min(sceneDistance, maxDistance);

    int steps = int(u.medium.w);
    float dt = distance / float(steps);
    float jitter = interleavedGradientNoise(gl_FragCoord.xy);
    float g = u.sunColor.w;
    vec3 sunLight = u.sunColor.rgb * phaseHG(dot(rd, -u.sunDirection.xyz), g);
    bool sun = dot(sunLight, sunLight) > 0.0;
    vec3 ambient = u.ambient.rgb / (4.0 * PI);
    int count = int(u.pointLightCount.x);

    vec3 scattered = vec3(0.0);
    float transmittance = 1.0;
    for (int s = 0; s < steps; ++s) {
        vec3 p = origin + rd * ((float(s) + jitter) * dt);
        float sigma = density(p);
        if (sigma <= 1e-6) {
            continue;
        }
        vec3 light = ambient;
        if (sun) {
            light += sunLight * sunVisibility(p);
        }
        for (int i = 0; i < count; ++i) {
            vec3 toLight = u.pointPositionRange[i].xyz - p;
            float ld = length(toLight);
            float range = u.pointPositionRange[i].w;
            if (ld >= range) {
                continue;
            }
            vec3 l = toLight / max(ld, 1e-4);
            float cone = 1.0;
            if (u.pointSpot[i].w > -1.5) {
                float c = clamp((dot(-l, u.pointSpot[i].xyz) - u.pointSpot[i].w) * u.pointRadiance[i].w, 0.0, 1.0);
                cone = c * c;
                if (cone <= 0.0) {
                    continue;
                }
            }
            light += u.pointRadiance[i].rgb * (pointAttenuation(ld, range) * cone * phaseHG(dot(rd, l), g)) *
                     localVisibility(i, p);
        }
        // Integração exata de um passo com densidade constante (sem absorção extra).
        float extinction = exp(-sigma * dt);
        scattered += transmittance * light * (1.0 - extinction);
        transmittance *= extinction;
        if (transmittance < 0.003) {
            break;
        }
    }
    outColor = vec4(scattered * u.ambient.w, transmittance);
}
