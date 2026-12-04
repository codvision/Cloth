#version 450

layout(location = 0) in vec3 inPosition;

layout(std140, set = 1, binding = 0) uniform ShadowUniforms {
    mat4 lightModelViewProj;
} u;

void main() {
    gl_Position = u.lightModelViewProj * vec4(inPosition, 1.0);
}
