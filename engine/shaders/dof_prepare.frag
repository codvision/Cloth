#version 450

// Profundidade de campo, etapa 1: a cena em meia resolução, com o círculo de confusão
// (alfa do HDR, normalizado e já com o peso da camada) convertido em pixels.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D scene;

layout(std140, set = 3, binding = 0) uniform DofPrepare {
    vec4 params; // xy: 1/tamanho da cena, z: raio à frente, w: raio atrás (pixels da meia resolução)
    vec4 extra;
} u;

void main() {
    vec2 t = u.params.xy * 0.5;
    vec4 a = texture(scene, vUv + vec2(-t.x, -t.y));
    vec4 b = texture(scene, vUv + vec2(t.x, -t.y));
    vec4 c = texture(scene, vUv + vec2(-t.x, t.y));
    vec4 d = texture(scene, vUv + vec2(t.x, t.y));
    // O que está mais à frente decide: bordas de objetos nítidos não herdam o desfoque do
    // fundo, e o primeiro plano desfocado avança um pouco sobre o resto.
    float coc = min(min(a.a, b.a), min(c.a, d.a));
    float pixels = coc < 0.0 ? coc * u.params.z : coc * u.params.w;
    outColor = vec4((a.rgb + b.rgb + c.rgb + d.rgb) * 0.25, pixels);
}
