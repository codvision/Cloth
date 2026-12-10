#version 450

// Profundidade de campo, etapa 3: desfoque por coleta num disco (espiral de Vogel), em
// meia resolução. Cada amostra entra se o desfoque dela alcança este pixel; quem não
// alcança é trocado pela cor do próprio pixel, então as bordas ficam na proporção certa.
// O alfa diz quanto do resultado substitui a imagem nítida.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D source; // rgb + raio em pixels (negativo = à frente)
layout(set = 2, binding = 1) uniform sampler2D tiles;  // r: maior raio à frente no bloco 8x8

layout(std140, set = 3, binding = 0) uniform DofBlur {
    vec4 params; // xy: 1/tamanho da meia resolução, z: raio máximo (pixels)
    vec4 extra;
} u;

const int SAMPLES = 64;
const float GOLDEN_ANGLE = 2.39996323;

void main() {
    vec4 center = textureLod(source, vUv, 0.0);
    float cc = center.a;

    // Primeiro plano desfocado por perto (blocos vizinhos) também alcança este pixel.
    ivec2 tile = ivec2(gl_FragCoord.xy) / 8;
    ivec2 lastTile = textureSize(tiles, 0) - 1;
    float nearMax = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            nearMax = max(nearMax, texelFetch(tiles, clamp(tile + ivec2(x, y), ivec2(0), lastTile), 0).r);
        }
    }
    float radius = min(max(abs(cc), nearMax), u.params.z);
    if (radius < 0.5) {
        outColor = vec4(center.rgb, 0.0);
        return;
    }

    vec3 sum = vec3(0.0);
    float covered = 0.0;
    for (int i = 0; i < SAMPLES; ++i) {
        float r = sqrt((float(i) + 0.5) / float(SAMPLES)) * radius;
        float angle = float(i) * GOLDEN_ANGLE;
        vec4 s = textureLod(source, vUv + vec2(cos(angle), sin(angle)) * r * u.params.xy, 0.0);
        float spread = abs(s.a);
        if (s.a > cc) {
            // A amostra está atrás deste pixel. Se ele está em foco ou no fundo, o fundo não
            // vaza por cima dele; se ele é primeiro plano desfocado, a borda deixa o fundo
            // aparecer (o desfoque do primeiro plano é meio transparente).
            spread = cc >= 0.0 ? min(spread, cc) : -cc;
        }
        float w = clamp(spread - r + 1.0, 0.0, 1.0);
        sum += mix(center.rgb, s.rgb, w);
        covered += w;
    }
    float blend = clamp(max(abs(cc) - 0.5, covered * 4.0 / float(SAMPLES)), 0.0, 1.0);
    outColor = vec4(sum / float(SAMPLES), blend);
}
