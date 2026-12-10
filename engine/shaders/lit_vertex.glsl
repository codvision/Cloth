// Vértice das malhas iluminadas. Incluído por lit.vert e lit_skinned.vert (com SKINNED).

#define MAX_JOINTS 128 // igual a Skeleton::kMaxJoints

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in vec4 inTangent;
#ifdef SKINNED
layout(location = 4) in uvec4 inJoints;
layout(location = 5) in vec4 inWeights;
#endif

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vUv;
layout(location = 3) out vec4 vTangent;
layout(location = 4) out vec4 vCurrentClip;  // sem o deslocamento do TAA
layout(location = 5) out vec4 vPreviousClip; // no quadro anterior (vetor de movimento)

layout(std140, set = 1, binding = 0) uniform DrawUniforms {
    mat4 viewProj;
    mat4 model;
    mat4 normalMatrix;
    mat4 motionCurrent;  // view-projeção sem deslocamento * modelo
    mat4 motionPrevious; // o mesmo no quadro anterior
} u;

#ifdef SKINNED
layout(std140, set = 1, binding = 1) uniform JointUniforms {
    mat4 joints[MAX_JOINTS];
} skin;

layout(std140, set = 1, binding = 2) uniform PreviousJointUniforms {
    mat4 joints[MAX_JOINTS];
} previousSkin;
#endif

void main() {
    vec4 position = vec4(inPosition, 1.0);
    vec4 previousPosition = position;
    vec3 normal = inNormal;
    vec3 tangent = inTangent.xyz;
#ifdef SKINNED
    // Skinning linear: média ponderada das matrizes das até 4 juntas do vértice.
    mat4 m = inWeights.x * skin.joints[inJoints.x] + inWeights.y * skin.joints[inJoints.y] +
             inWeights.z * skin.joints[inJoints.z] + inWeights.w * skin.joints[inJoints.w];
    mat4 pm = inWeights.x * previousSkin.joints[inJoints.x] + inWeights.y * previousSkin.joints[inJoints.y] +
              inWeights.z * previousSkin.joints[inJoints.z] + inWeights.w * previousSkin.joints[inJoints.w];
    previousPosition = pm * position;
    position = m * position;
    normal = mat3(m) * normal;
    tangent = mat3(m) * tangent;
#endif
    vec4 world = u.model * position;
    vWorldPos = world.xyz;
    vNormal = mat3(u.normalMatrix) * normal;
    vUv = inUv;
    vTangent = vec4(mat3(u.model) * tangent, inTangent.w);
    gl_Position = u.viewProj * world;
    vCurrentClip = u.motionCurrent * position;
    vPreviousClip = u.motionPrevious * previousPosition;
}
