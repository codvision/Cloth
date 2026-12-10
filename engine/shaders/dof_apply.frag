#version 450

// Profundidade de campo, etapa 4: mistura o desfoque (meia resolução) sobre a cena.
// O pipeline mistura pelo alfa e mantém o alfa da cena.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D blurred;

layout(std140, set = 3, binding = 0) uniform DofApply {
    vec4 params; // xy: 1/tamanho da meia resolução
    vec4 extra;
} u;

void main() {
    // Filtro tenda pequeno na cor: suaviza o padrão da espiral ao ampliar.
    vec2 t = u.params.xy * 0.5;
    vec3 color = (texture(blurred, vUv + vec2(-t.x, -t.y)).rgb + texture(blurred, vUv + vec2(t.x, -t.y)).rgb +
                  texture(blurred, vUv + vec2(-t.x, t.y)).rgb + texture(blurred, vUv + vec2(t.x, t.y)).rgb) * 0.25;
    outColor = vec4(color, texture(blurred, vUv).a);
}
