// Luzes locais: queda com a distância e consulta ao atlas de sombras (LightShadows.h).
// Usado pela iluminação dos objetos (lit.frag) e pela névoa volumétrica.

// Queda física (inverso do quadrado) que chega suavemente a zero no alcance
// (Karis, "Real Shading in Unreal Engine 4").
float pointAttenuation(float distance, float range) {
    float ratio = distance / range;
    float window = clamp(1.0 - ratio * ratio * ratio * ratio, 0.0, 1.0);
    return window * window / (distance * distance + 1.0);
}

// Ladrilho que um ponto usa. Spot: o próprio `first`. Pontual: first + face do eixo
// dominante da direção luz -> ponto (+X, -X, +Y, -Y, +Z, -Z).
int shadowTile(int first, bool point, vec3 fromLight) {
    if (!point) {
        return first;
    }
    vec3 a = abs(fromLight);
    if (a.x >= a.y && a.x >= a.z) {
        return first + (fromLight.x >= 0.0 ? 0 : 1);
    }
    if (a.y >= a.z) {
        return first + (fromLight.y >= 0.0 ? 2 : 3);
    }
    return first + (fromLight.z >= 0.0 ? 4 : 5);
}

// Onde um ponto cai no atlas: coordenada, limites do ladrilho (com margem para o filtro)
// e profundidade. Falso se o ponto está fora do frustum do ladrilho.
bool atlasPosition(mat4 tileMatrix, int tile, vec3 worldPos, float perRow, float texel,
                   out vec2 uv, out vec2 lo, out vec2 hi, out float depth) {
    vec4 clip = tileMatrix * vec4(worldPos, 1.0);
    if (clip.w <= 0.0) {
        return false;
    }
    vec3 p = clip.xyz / clip.w;
    vec2 local = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    if (any(lessThan(local, vec2(0.0))) || any(greaterThan(local, vec2(1.0))) || p.z >= 1.0) {
        return false;
    }
    float scale = 1.0 / perRow;
    vec2 origin = vec2(mod(float(tile), perRow), floor(float(tile) / perRow)) * scale;
    lo = origin + vec2(1.5 * texel);
    hi = origin + vec2(scale - 1.5 * texel);
    uv = origin + local * scale;
    depth = p.z;
    return true;
}
