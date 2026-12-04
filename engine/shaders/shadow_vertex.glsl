// Vértice do mapa de sombra. Incluído por shadow.vert e shadow_skinned.vert (com SKINNED).

#define MAX_JOINTS 128

layout(location = 0) in vec3 inPosition;
#ifdef SKINNED
layout(location = 4) in uvec4 inJoints;
layout(location = 5) in vec4 inWeights;
#endif

layout(std140, set = 1, binding = 0) uniform ShadowUniforms {
    mat4 lightModelViewProj;
} u;

#ifdef SKINNED
layout(std140, set = 1, binding = 1) uniform JointUniforms {
    mat4 joints[MAX_JOINTS];
} skin;
#endif

void main() {
    vec4 position = vec4(inPosition, 1.0);
#ifdef SKINNED
    mat4 m = inWeights.x * skin.joints[inJoints.x] + inWeights.y * skin.joints[inJoints.y] +
             inWeights.z * skin.joints[inJoints.z] + inWeights.w * skin.joints[inJoints.w];
    position = m * position;
#endif
    gl_Position = u.lightModelViewProj * position;
}
