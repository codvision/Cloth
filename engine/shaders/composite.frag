#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Composição final: HDR + bloom, exposição, correção de cor (balanço de branco, contraste,
// saturação), tonemapping ACES, vinheta, sombras/meios-tons/realces, gama e LUT 3D.
// A ordem é a de izi::ColorGrading. A luminância vai no alfa para o FXAA.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D hdr;
layout(set = 2, binding = 1) uniform sampler2D bloom;
layout(set = 2, binding = 2) uniform sampler3D lut;

layout(std140, set = 3, binding = 0) uniform Composite {
    vec4 params;          // x: exposição, y: intensidade do bloom, z: vinheta, w: aspecto
    vec4 extra;           // x: 1/número de níveis do bloom
    vec4 whiteBalance[3]; // colunas da matriz (RGB linear)
    vec4 grading;         // x: contraste, y: saturação, z: força da LUT, w: lado da LUT
    vec4 shadows;
    vec4 midtones;
    vec4 highlights;
    vec4 lutDomainMin;
    vec4 lutDomainMax;
} u;

void main() {
    vec3 color = texture(hdr, vUv).rgb;
    color = mix(color, texture(bloom, vUv).rgb * u.extra.x, u.params.y);
    color *= u.params.x;

    // Correção em HDR (antes do tonemapping, como numa câmera).
    color = max(mat3(u.whiteBalance[0].xyz, u.whiteBalance[1].xyz, u.whiteBalance[2].xyz) * color, 0.0);
    if (u.grading.x != 1.0) {
        const float midGrey = log2(0.18);
        color = exp2((log2(max(color, vec3(1e-6))) - midGrey) * u.grading.x + midGrey);
    }
    if (u.grading.y != 1.0) {
        color = max(mix(vec3(luminance(color)), color, u.grading.y), 0.0);
    }

    color = tonemapACES(color);

    vec2 p = (vUv - 0.5) * vec2(u.params.w, 1.0);
    float vignette = 1.0 - u.params.z * smoothstep(0.35, 1.1, length(p));
    color *= vignette;

    // Sombras, meios-tons e realces: cada faixa de brilho ganha a sua cor.
    float l = luminance(color);
    float ws = 1.0 - smoothstep(0.0, 0.5, l);
    float wh = smoothstep(0.5, 1.0, l);
    color *= u.shadows.rgb * ws + u.midtones.rgb * (1.0 - ws - wh) + u.highlights.rgb * wh;

    color = pow(max(color, 0.0), vec3(1.0 / 2.2));

    // LUT 3D sobre a imagem final (centro dos texels nas pontas).
    if (u.grading.z > 0.0) {
        float n = u.grading.w;
        vec3 uvw = clamp((color - u.lutDomainMin.rgb) / max(u.lutDomainMax.rgb - u.lutDomainMin.rgb, vec3(1e-6)), 0.0, 1.0);
        uvw = uvw * ((n - 1.0) / n) + 0.5 / n;
        color = mix(color, textureLod(lut, uvw, 0.0).rgb, u.grading.z);
    }
    outColor = vec4(color, luminance(color));
}
