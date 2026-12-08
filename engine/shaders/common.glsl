// Funções compartilhadas pelos shaders da IziEngine.
// Convenções do SDL GPU (SPIR-V):
//   vertex:   samplers no set 0, uniforms no set 1
//   fragment: samplers no set 2, uniforms no set 3

const float PI = 3.14159265359;

// Cor da atmosfera numa direção: horizonte (cor da névoa) clareado na direção do sol.
// Usada pelo céu e pela névoa dos objetos, para que os dois combinem.
vec3 atmosphereColor(vec3 dir, vec3 horizon, vec3 towardSun, vec3 sunColor, float sunScatter) {
    float s = max(dot(dir, towardSun), 0.0);
    return horizon + sunColor * sunScatter * (0.12 * pow(s, 4.0) + 0.35 * pow(s, 32.0));
}

float luminance(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 tonemapACES(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// Ruído por pixel bem distribuído (Jimenez, "Next Generation Post Processing in Call of
// Duty"): desloca o início das amostras para trocar faixas por um grão fino.
float interleavedGradientNoise(vec2 pixel) {
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}
