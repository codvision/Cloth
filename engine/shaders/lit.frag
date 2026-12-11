#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "lights.glsl"

// Iluminação física (PBR metallic/roughness, GGX + Smith + Schlick), sol com sombra,
// luzes pontuais, luz do céu (IBL) e névoa atmosférica. Saída em HDR linear.

#define MAX_SHADOW_TILES 64 // igual a shadows::kMaxTiles (LightShadows.h)

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUv;
layout(location = 3) in vec4 vTangent;

layout(location = 4) in vec4 vCurrentClip;
layout(location = 5) in vec4 vPreviousClip;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outVelocity; // xy: deslocamento na tela desde o quadro anterior (uv)

layout(set = 2, binding = 0) uniform sampler2DShadow shadowMap;
layout(set = 2, binding = 1) uniform sampler2D baseColorMap;
layout(set = 2, binding = 2) uniform sampler2D metallicRoughnessMap; // G: rugosidade, B: metálico
layout(set = 2, binding = 3) uniform sampler2D normalMap;
layout(set = 2, binding = 4) uniform sampler2D occlusionMap;         // R
layout(set = 2, binding = 5) uniform sampler2D emissiveMap;
layout(set = 2, binding = 6) uniform sampler2DShadow localShadowAtlas; // sombras das luzes locais
layout(set = 2, binding = 7) uniform samplerCube environmentMap;        // céu pré-filtrado (um mip por rugosidade)
// Luz indireta (sondas de luz): uma textura 3D por cor, rgba = coeficientes (c0, c1, c2, c3)
// dos harmônicos de ordem 1 de cada sonda (LightProbes.h).
layout(set = 2, binding = 8) uniform sampler3D probeRed;
layout(set = 2, binding = 9) uniform sampler3D probeGreen;
layout(set = 2, binding = 10) uniform sampler3D probeBlue;

layout(std140, set = 3, binding = 0) uniform FrameUniforms {
    vec4 sunDirection;   // xyz: direção em que a luz viaja
    vec4 sunColor;       // rgb * intensidade
    vec4 skyAmbient;
    vec4 groundAmbient;
    vec4 fogColor;       // rgb: horizonte, w: brilho da névoa na direção do sol
    vec4 cameraPosition;
    vec4 fogParams;      // x: densidade, y: início
    vec4 shadowParams;   // x: ligada, y: 1/resolução, z: bias na normal (m), w: suavidade
    vec4 skyZenith;      // rgb: cor do céu no alto (o que superfícies lisas refletem)
    vec4 groundRadiance; // rgb: brilho aproximado do chão iluminado (reflexos para baixo)
    vec4 environmentParams; // x: luz difusa do panorama (harmônicos), y: último mip, z: força dos reflexos
    vec4 depthOfField;      // x: distância do foco, y: faixa nítida (total), z: ligada
    vec4 frameParams;       // x: deslocamento do pontilhado (muda a cada quadro com TAA)
    vec4 irradiance[9];     // harmônicos esféricos da luz do céu (já divididos por PI)
    mat4 lightViewProj;
    vec4 clusterParams;     // x, y: blocos da tela, z: fatias de profundidade, w: quantidade de luzes
    vec4 clusterDepth;      // x: profundidade da 1ª fatia, y: escala log das fatias, zw: pixels por bloco
    vec4 cameraForward;     // xyz: direção do centro da tela
    vec4 localShadowParams; // x: ladrilhos por linha, y: 1/tamanho do atlas, z: suavidade
    vec4 probeOrigin;       // xyz: primeira sonda, w: ligada
    vec4 probeGrid;         // xyz: sondas por eixo, w: 1 / espaçamento
    vec4 probeParams;       // x: intensidade, y: oclusão dos reflexos
    mat4 shadowTiles[MAX_SHADOW_TILES];        // mundo -> clip de cada ladrilho do atlas
} f;

// Luzes locais (Forward+): todas as luzes visíveis, a lista de cada cluster e o índice
// delas (LightClusters.h). No SDL GPU, os buffers vêm depois das 11 texturas.
struct Light {
    vec4 positionRange; // xyz: posição, w: alcance
    vec4 radiance;      // rgb: cor * intensidade, w: 1 / (cos interno - cos externo)
    vec4 spot;          // xyz: direção do cone, w: cos externo (< -1: luz pontual)
    vec4 shadow;        // x: primeiro ladrilho (< 0: sem sombra), y: texel a 1 m
};
layout(std430, set = 2, binding = 11) readonly buffer LightBuffer {
    Light lights[];
};
layout(std430, set = 2, binding = 12) readonly buffer ClusterBuffer {
    uvec2 clusters[]; // x: início em lightIndices, y: quantidade
};
layout(std430, set = 2, binding = 13) readonly buffer LightIndexBuffer {
    uint lightIndices[];
};

layout(std140, set = 3, binding = 1) uniform MaterialUniforms {
    vec4 baseColor;
    vec4 emissive;       // rgb * intensidade
    vec4 params;         // x: metálico, y: rugosidade, z: força do normal map, w: força da oclusão
    vec4 alpha;          // x: limite de recorte (< 0 = sem recorte), y: esmaecimento (0 = opaco),
                         // z: desfoque da camada (profundidade de campo)
} m;

// Círculo de confusão normalizado (igual a dof::circleOfConfusion), já com o peso da
// camada: vai no alfa do HDR para a etapa de profundidade de campo.
float circleOfConfusion(float dist) {
    if (f.depthOfField.z < 0.5) {
        return 0.0;
    }
    float offset = dist - f.depthOfField.x;
    float outside = max(abs(offset) - f.depthOfField.y * 0.5, 0.0);
    return clamp(sign(offset) * outside / max(dist, 1e-3), -1.0, 1.0) * m.alpha.z;
}

float distributionGGX(float NdotH, float a) {
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

float visibilitySmith(float NdotV, float NdotL, float a) {
    float k = a * 0.5;
    float gv = NdotV / (NdotV * (1.0 - k) + k);
    float gl = NdotL / (NdotL * (1.0 - k) + k);
    return gv * gl / max(4.0 * NdotV * NdotL, 1e-4);
}

vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(1.0 - cosTheta, 5.0);
}

// Aproximação analítica da BRDF integrada (Karis, "Physically Based Shading on Mobile").
vec3 environmentBRDF(vec3 f0, float roughness, float NdotV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    return f0 * ab.x + ab.y;
}

vec3 hemisphere(vec3 dir) {
    return mix(f.groundAmbient.rgb, f.skyAmbient.rgb, clamp(dir.z * 0.5 + 0.5, 0.0, 1.0)); // Z para cima
}

// Luz difusa do céu na direção da normal: com panorama, os harmônicos esféricos dele; no
// céu procedural, as cores de céu e chão escolhidas na cena.
vec3 ambientDiffuse(vec3 n) {
    if (f.environmentParams.x < 0.5) {
        return hemisphere(n);
    }
    vec3 e = f.irradiance[0].rgb + f.irradiance[1].rgb * n.y + f.irradiance[2].rgb * n.z +
             f.irradiance[3].rgb * n.x + f.irradiance[4].rgb * (n.x * n.y) + f.irradiance[5].rgb * (n.y * n.z) +
             f.irradiance[6].rgb * (3.0 * n.z * n.z - 1.0) + f.irradiance[7].rgb * (n.x * n.z) +
             f.irradiance[8].rgb * (n.x * n.x - n.y * n.y);
    return max(e, vec3(0.0));
}

// Quanto as sondas valem neste ponto: 1 dentro da grade, some até meia célula para fora.
float probeWeight(vec3 p) {
    if (f.probeOrigin.w < 0.5) {
        return 0.0;
    }
    vec3 cell = (p - f.probeOrigin.xyz) * f.probeGrid.w;
    vec3 inside = min(cell, f.probeGrid.xyz - 1.0 - cell); // distância à borda, em células
    return clamp(1.0 + 2.0 * min(min(inside.x, inside.y), inside.z), 0.0, 1.0);
}

// Luz indireta das sondas (interpolação trilinear no hardware), como ambientDiffuse.
vec3 probeIrradiance(vec3 p, vec3 n) {
    vec3 uvw = ((p - f.probeOrigin.xyz) * f.probeGrid.w + 0.5) / f.probeGrid.xyz;
    vec4 basis = vec4(1.0, n.y, n.z, n.x);
    vec3 e = vec3(dot(texture(probeRed, uvw), basis), dot(texture(probeGreen, uvw), basis),
                  dot(texture(probeBlue, uvw), basis));
    return max(e, vec3(0.0)) * f.probeParams.x;
}

// Resposta de uma luz direcional (difuso + especular) já multiplicada por N.L.
vec3 directLight(vec3 n, vec3 v, vec3 l, vec3 albedo, float metallic, float a, vec3 f0) {
    float NdotL = max(dot(n, l), 0.0);
    if (NdotL <= 0.0) {
        return vec3(0.0);
    }
    vec3 h = normalize(v + l);
    float NdotV = max(dot(n, v), 1e-4);
    vec3 F = fresnelSchlick(max(dot(v, h), 0.0), f0);
    vec3 kd = (1.0 - F) * (1.0 - metallic);
    vec3 specular = F * distributionGGX(max(dot(n, h), 0.0), a) * visibilitySmith(NdotV, NdotL, a) * PI;
    return (kd * albedo + specular) * NdotL;
}

float sunShadow(vec3 worldPos, vec3 n, float NdotL) {
    if (f.shadowParams.x < 0.5) {
        return 1.0;
    }
    // Desloca o ponto na direção da normal: evita "acne" sem descolar a sombra do objeto.
    float bias = f.shadowParams.z * (1.0 + 2.0 * (1.0 - NdotL));
    vec4 clip = f.lightViewProj * vec4(worldPos + n * bias, 1.0);
    vec3 p = clip.xyz / clip.w;
    vec2 uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || p.z > 1.0) {
        return 1.0;
    }
    // PCF 4x4 com filtragem bilinear do hardware.
    float texel = f.shadowParams.y * f.shadowParams.w;
    float sum = 0.0;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            vec2 offset = (vec2(x, y) - 1.5) * texel;
            sum += texture(shadowMap, vec3(uv + offset, p.z));
        }
    }
    return sum / 16.0;
}

// Sombra de uma luz local (filtro 3x3 preso dentro do ladrilho).
float localShadow(Light light, vec3 worldPos, vec3 n, float NdotL, float distance) {
    int first = int(light.shadow.x);
    if (first < 0) {
        return 1.0;
    }
    int tile = shadowTile(first, light.spot.w < -1.5, worldPos - light.positionRange.xyz);
    // Deslocamento na normal do tamanho de ~1,5 texel naquela distância.
    float offset = light.shadow.y * distance * (1.5 + 2.0 * (1.0 - NdotL));
    vec2 uv;
    vec2 lo;
    vec2 hi;
    float depth;
    if (!atlasPosition(f.shadowTiles[tile], tile, worldPos + n * offset, f.localShadowParams.x,
                       f.localShadowParams.y, uv, lo, hi, depth)) {
        return 1.0;
    }
    float spread = f.localShadowParams.y * f.localShadowParams.z;
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            sum += texture(localShadowAtlas, vec3(clamp(uv + vec2(x, y) * spread, lo, hi), depth));
        }
    }
    return sum / 9.0;
}

// Limiar de Bayer 4x4: esmaecer sem ordenar transparências (os pixels somem em padrão fino).
float bayer4(vec2 pixel) {
    ivec2 p = ivec2(mod(pixel, 4.0));
    int index = p.x + p.y * 4;
    const float matrix[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0,
                                       3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    return (matrix[index] + 0.5) / 16.0;
}

void main() {
    vec4 base = m.baseColor * texture(baseColorMap, vUv);
    if (m.alpha.x >= 0.0 && base.a < m.alpha.x) {
        discard;
    }
    // Objeto entre a câmera e o jogador: vazado.
    // Com TAA o padrão muda a cada quadro e a média vira transparência lisa.
    if (m.alpha.y > 0.0 && fract(bayer4(gl_FragCoord.xy) + f.frameParams.x) < m.alpha.y) {
        discard;
    }

    vec3 n = normalize(vNormal);
    if (!gl_FrontFacing) {
        n = -n;
    }
    // Normal map no espaço tangente.
    vec3 t = vTangent.xyz - n * dot(n, vTangent.xyz);
    if (dot(t, t) > 1e-8) {
        t = normalize(t);
        vec3 b = cross(n, t) * (vTangent.w < 0.0 ? -1.0 : 1.0);
        vec3 tn = texture(normalMap, vUv).xyz * 2.0 - 1.0;
        tn.xy *= m.params.z;
        n = normalize(mat3(t, b, n) * tn);
    }
    vec3 toCamera = f.cameraPosition.xyz - vWorldPos;
    float dist = length(toCamera);
    vec3 v = toCamera / max(dist, 1e-4);
    vec3 l = normalize(-f.sunDirection.xyz);

    vec3 albedo = base.rgb;
    vec4 mr = texture(metallicRoughnessMap, vUv);
    float metallic = clamp(m.params.x * mr.b, 0.0, 1.0);
    float roughness = clamp(m.params.y * mr.g, 0.04, 1.0);
    float occlusion = mix(1.0, texture(occlusionMap, vUv).r, m.params.w);
    float a = roughness * roughness;
    vec3 f0 = mix(vec3(0.04), albedo, metallic);

    float NdotL = max(dot(n, l), 0.0);
    float NdotV = max(dot(n, v), 1e-4);

    // Sol. As intensidades da engine já incluem o fator PI (intensidade 1 = Lambert puro).
    float shadow = NdotL > 0.0 ? sunShadow(vWorldPos, n, NdotL) : 0.0;
    vec3 color = directLight(n, v, l, albedo, metallic, a, f0) * f.sunColor.rgb * shadow;

    // Luzes pontuais e spots: só as do cluster deste pixel.
    float viewDepth = max(dot(vWorldPos - f.cameraPosition.xyz, f.cameraForward.xyz), f.clusterDepth.x);
    ivec2 tiles = ivec2(f.clusterParams.xy);
    ivec2 tileOf = clamp(ivec2(gl_FragCoord.xy / f.clusterDepth.zw), ivec2(0), tiles - 1);
    int slice = clamp(int(log(viewDepth / f.clusterDepth.x) * f.clusterDepth.y), 0, int(f.clusterParams.z) - 1);
    uvec2 cluster = clusters[tileOf.x + tileOf.y * tiles.x + slice * tiles.x * tiles.y];
    for (uint k = 0u; k < cluster.y; ++k) {
        Light light = lights[lightIndices[cluster.x + k]];
        vec3 toLight = light.positionRange.xyz - vWorldPos;
        float d = length(toLight);
        float range = light.positionRange.w;
        if (d >= range) {
            continue;
        }
        vec3 pl = toLight / max(d, 1e-4);
        float cone = 1.0;
        if (light.spot.w > -1.5) {
            // Spot: cheia dentro do ângulo interno, some suavemente até o externo.
            float t = clamp((dot(-pl, light.spot.xyz) - light.spot.w) * light.radiance.w, 0.0, 1.0);
            cone = t * t;
            if (cone <= 0.0) {
                continue;
            }
        }
        float pNdotL = dot(n, pl);
        if (pNdotL <= 0.0) {
            continue;
        }
        float visible = localShadow(light, vWorldPos, n, pNdotL, d);
        if (visible <= 0.0) {
            continue;
        }
        color += directLight(n, v, pl, albedo, metallic, a, f0) * light.radiance.rgb *
                 (pointAttenuation(d, range) * cone * visible);
    }

    // Luz do céu: difusa na normal e reflexo no cubo pré-filtrado (mip pela rugosidade).
    vec3 r = reflect(-v, n);
    vec3 ambientSpecular = textureLod(environmentMap, r, roughness * f.environmentParams.y).rgb * f.environmentParams.z;
    vec3 envBRDF = environmentBRDF(f0, roughness, NdotV);
    vec3 diffuseLight = ambientDiffuse(n);
    // Dentro do volume de sondas, a luz indireta assada substitui a do céu. O ponto anda um
    // pouco para fora da superfície (sondas atrás dela, dentro da parede, não escurecem).
    // Onde ela é mais fraca que o céu (interiores, cantos), os reflexos do céu também somem.
    vec3 probePoint = vWorldPos + n * (0.35 / max(f.probeGrid.w, 1e-3));
    float probe = probeWeight(probePoint);
    if (probe > 0.0) {
        vec3 indirect = probeIrradiance(probePoint, n);
        float ratio = clamp(luminance(indirect) / max(luminance(diffuseLight), 1e-4), 0.0, 1.0);
        ambientSpecular *= mix(1.0, ratio, probe * f.probeParams.y);
        diffuseLight = mix(diffuseLight, indirect, probe);
    }
    color += (diffuseLight * albedo * (1.0 - metallic) + ambientSpecular * envBRDF) * occlusion;

    color += m.emissive.rgb * texture(emissiveMap, vUv).rgb;

    // Perspectiva atmosférica: quanto mais longe, mais a cor some na névoa.
    float fog = 1.0 - exp(-f.fogParams.x * max(dist - f.fogParams.y, 0.0));
    vec3 fogColor = atmosphereColor(-v, f.fogColor.rgb, l, f.sunColor.rgb, f.fogColor.w);
    color = mix(color, fogColor, clamp(fog, 0.0, 1.0));

    outColor = vec4(color, circleOfConfusion(dist));
    vec2 current = vCurrentClip.xy / vCurrentClip.w;
    vec2 previous = vPreviousClip.xy / vPreviousClip.w;
    outVelocity = vec4((current - previous) * vec2(0.5, -0.5), 0.0, 1.0);
}
