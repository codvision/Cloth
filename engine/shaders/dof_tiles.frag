#version 450

// Profundidade de campo, etapa 2: o maior desfoque à frente em cada bloco de 8x8 pixels
// (da meia resolução). O desfoque sabe assim até onde o primeiro plano se espalha.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D source; // rgb + raio em pixels (negativo = à frente)

void main() {
    ivec2 size = textureSize(source, 0);
    ivec2 origin = ivec2(gl_FragCoord.xy) * 8;
    float nearMax = 0.0;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            ivec2 p = min(origin + ivec2(x, y), size - 1);
            nearMax = max(nearMax, -texelFetch(source, p, 0).a);
        }
    }
    outColor = vec4(nearMax, 0.0, 0.0, 1.0);
}
