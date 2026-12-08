#version 450

// Aplica a névoa volumétrica (meia resolução) sobre a cena em HDR. A ampliação dá mais
// peso às amostras com profundidade parecida com a do pixel, para a névoa de trás não
// vazar sobre a borda de um objeto da frente. Mistura: cena * transmitância + luz.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D volume;
layout(set = 2, binding = 1) uniform sampler2D sceneDepth;

layout(std140, set = 3, binding = 0) uniform ApplyUniforms {
    vec4 params; // xy: tamanho da textura da névoa, z: near, w: far
} u;

float linearDepth(float d) {
    return u.params.z * u.params.w / (u.params.w - d * (u.params.w - u.params.z));
}

void main() {
    // Filtro 3x3 em volta do texel mais próximo: o peso cai com a distância (gaussiana) e
    // com a diferença de profundidade. Suaviza o grão do ruído da marcha.
    vec2 size = u.params.xy;
    vec2 pos = vUv * size - 0.5;
    ivec2 nearest = ivec2(floor(pos + 0.5));
    float center = linearDepth(texture(sceneDepth, vUv).r);
    vec4 sum = vec4(0.0);
    float total = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 c = clamp(nearest + ivec2(x, y), ivec2(0), ivec2(size) - 1);
            vec2 d = vec2(c) - pos;
            float spatial = exp(-dot(d, d) * 0.9);
            float z = linearDepth(texture(sceneDepth, (vec2(c) + 0.5) / size).r);
            float w = spatial / (1e-3 + abs(z - center) / max(center, 1e-3) * 8.0) + 1e-6;
            sum += texelFetch(volume, c, 0) * w;
            total += w;
        }
    }
    outColor = sum / total;
}
