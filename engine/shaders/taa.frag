#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Antisserrilhado temporal: mistura o quadro atual (deslocado menos de um pixel) com o
// histórico reprojetado pelo vetor de movimento. O histórico é recortado à vizinhança 3x3
// do quadro atual (média ± desvio, em YCoCg), o que evita rastros quando algo aparece ou
// some. Tudo pesado por 1/(1 + luminância): brilhos fortes não piscam.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D current;  // HDR do quadro (alfa: profundidade de campo)
layout(set = 2, binding = 1) uniform sampler2D history;  // resultado do quadro anterior
layout(set = 2, binding = 2) uniform sampler2D sceneDepth;
layout(set = 2, binding = 3) uniform sampler2D velocity; // xy: deslocamento em uv desde o quadro anterior

layout(std140, set = 3, binding = 0) uniform TaaUniforms {
    mat4 inverseViewProj;  // do quadro atual, sem deslocamento
    mat4 previousViewProj; // do quadro anterior, sem deslocamento
    vec4 params;           // xy: 1/tamanho, z: histórico válido, w: peso mínimo do quadro atual
} u;

vec3 toYCoCg(vec3 c) {
    return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25)));
}

vec3 fromYCoCg(vec3 c) {
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Comprime o HDR para a mistura (e volta depois): um pixel muito claro não domina.
vec3 compress(vec3 c) {
    return c / (1.0 + luminance(c));
}

vec3 expand(vec3 c) {
    return c / max(1.0 - luminance(c), 1e-3);
}

// Histórico com Catmull-Rom em 5 leituras bilineares: não borra a cada quadro.
vec3 sampleHistory(vec2 uv) {
    vec2 size = 1.0 / u.params.xy;
    vec2 position = uv * size;
    vec2 center = floor(position - 0.5) + 0.5;
    vec2 f = position - center;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 t0 = (center - 1.0) * u.params.xy;
    vec2 t12 = (center + w2 / w12) * u.params.xy;
    vec2 t3 = (center + 2.0) * u.params.xy;
    float a = w12.x * w0.y, b = w0.x * w12.y, c = w12.x * w12.y, d = w3.x * w12.y, e = w12.x * w3.y;
    vec3 sum = textureLod(history, vec2(t12.x, t0.y), 0.0).rgb * a + textureLod(history, vec2(t0.x, t12.y), 0.0).rgb * b +
               textureLod(history, t12, 0.0).rgb * c + textureLod(history, vec2(t3.x, t12.y), 0.0).rgb * d +
               textureLod(history, vec2(t12.x, t3.y), 0.0).rgb * e;
    return max(sum / (a + b + c + d + e), vec3(0.0));
}

// Corta `point` na caixa (centro ± extensão), andando em direção ao centro.
vec3 clipToBox(vec3 point, vec3 center, vec3 extent) {
    vec3 offset = point - center;
    vec3 units = abs(offset / max(extent, vec3(1e-5)));
    float largest = max(units.x, max(units.y, units.z));
    return largest > 1.0 ? center + offset / largest : point;
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 last = textureSize(current, 0) - 1;
    vec4 here = texelFetch(current, pixel, 0);

    // Vizinhança 3x3: média e desvio (para o recorte) e o ponto mais próximo da câmera
    // (o movimento dele vale para as bordas, que assim não deixam rastro).
    vec3 m1 = vec3(0.0);
    vec3 m2 = vec3(0.0);
    float closest = 1.0;
    ivec2 closestPixel = pixel;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 p = clamp(pixel + ivec2(x, y), ivec2(0), last);
            vec3 c = toYCoCg(compress(texelFetch(current, p, 0).rgb));
            m1 += c;
            m2 += c * c;
            float d = texelFetch(sceneDepth, p, 0).r;
            if (d < closest) {
                closest = d;
                closestPixel = p;
            }
        }
    }
    vec3 mean = m1 / 9.0;
    vec3 deviation = sqrt(max(m2 / 9.0 - mean * mean, vec3(0.0)));

    vec3 currentColor = compress(here.rgb);
    if (u.params.z < 0.5) {
        outColor = here;
        return;
    }

    // Onde o ponto estava no quadro anterior: objetos pelo vetor de movimento; o céu (sem
    // geometria) pela câmera.
    vec2 previousUv;
    if (closest < 1.0) {
        previousUv = vUv - texelFetch(velocity, closestPixel, 0).xy;
    } else {
        vec4 world = u.inverseViewProj * vec4(vUv.x * 2.0 - 1.0, 1.0 - vUv.y * 2.0, 1.0, 1.0);
        vec4 clip = u.previousViewProj * vec4(world.xyz / world.w, 1.0);
        previousUv = vec2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
    }
    if (any(lessThan(previousUv, vec2(0.0))) || any(greaterThan(previousUv, vec2(1.0)))) {
        outColor = here; // veio de fora da tela
        return;
    }

    vec3 previous = toYCoCg(compress(sampleHistory(previousUv)));
    previous = clipToBox(previous, mean, deviation * 1.25);
    previous = fromYCoCg(previous);

    // Mais peso ao quadro atual quando há movimento (o histórico reprojetado é mais borrado).
    float motion = length((vUv - previousUv) / u.params.xy);
    float weight = mix(u.params.w, 0.35, clamp(motion / 20.0, 0.0, 1.0));
    vec3 resolved = expand(mix(previous, currentColor, weight));
    if (any(isnan(resolved)) || any(isinf(resolved))) {
        resolved = here.rgb;
    }
    outColor = vec4(resolved, here.a);
}
