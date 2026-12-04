#version 450

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;

layout(location = 0) out vec4 outColor;

// SDL GPU (SPIR-V): uniform buffers do fragment shader ficam no set 3.
layout(std140, set = 3, binding = 0) uniform FrameUniforms {
    vec4 sunDirection;
    vec4 sunColor;
    vec4 skyAmbient;
    vec4 groundAmbient;
    vec4 fogColor;
    vec4 cameraPosition;
    vec4 params; // x: densidade da névoa, y: início da névoa, z: exposição
} f;

vec3 tonemapACES(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec3 n = normalize(vNormal);
    vec3 toLight = normalize(-f.sunDirection.xyz);

    float diffuse = max(dot(n, toLight), 0.0);
    vec3 ambient = mix(f.groundAmbient.rgb, f.skyAmbient.rgb, n.y * 0.5 + 0.5);
    vec3 color = vColor.rgb * (ambient + f.sunColor.rgb * diffuse);

    // Perspectiva atmosférica: quanto mais fundo na cena, mais a cor some na névoa.
    float dist = length(vWorldPos - f.cameraPosition.xyz);
    float fog = 1.0 - exp(-f.params.x * max(dist - f.params.y, 0.0));
    color = mix(color, f.fogColor.rgb, clamp(fog, 0.0, 1.0));

    color = tonemapACES(color * f.params.z);
    outColor = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
