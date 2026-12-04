#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in vec4 inTangent;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vUv;
layout(location = 3) out vec4 vTangent;

layout(std140, set = 1, binding = 0) uniform DrawUniforms {
    mat4 viewProj;
    mat4 model;
    mat4 normalMatrix;
} u;

void main() {
    vec4 world = u.model * vec4(inPosition, 1.0);
    vWorldPos = world.xyz;
    vNormal = mat3(u.normalMatrix) * inNormal;
    vUv = inUv;
    vTangent = vec4(mat3(u.model) * inTangent.xyz, inTangent.w);
    gl_Position = u.viewProj * world;
}
