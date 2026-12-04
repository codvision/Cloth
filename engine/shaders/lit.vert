#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec4 vColor;

// SDL GPU (SPIR-V): uniform buffers do vertex shader ficam no set 1.
layout(std140, set = 1, binding = 0) uniform DrawUniforms {
    mat4 viewProj;
    mat4 model;
    mat4 normalMatrix;
    vec4 color;
} u;

void main() {
    vec4 world = u.model * vec4(inPosition, 1.0);
    vWorldPos = world.xyz;
    vNormal = mat3(u.normalMatrix) * inNormal;
    vColor = u.color;
    gl_Position = u.viewProj * world;
}
