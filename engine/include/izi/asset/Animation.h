#pragma once

#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace izi {

// Animação esquelética na CPU, no modelo do glTF: um esqueleto (juntas em árvore),
// clipes com curvas por junta, e as funções para amostrar, misturar e gerar as matrizes
// de skinning que vão para a GPU. Não depende de GPU: é testado em izi_tests.

// Pose local de uma junta (relativa à junta pai).
struct JointPose {
    glm::vec3 translation{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};

    glm::mat4 matrix() const;
};

struct Joint {
    std::string name;
    int parent = -1;                  // índice em Skeleton::joints, -1 = raiz
    glm::mat4 inverseBind{1.0f};      // do espaço do modelo para o espaço da junta
    JointPose rest;                   // pose de descanso (a do arquivo)
};

struct Skeleton {
    static constexpr std::size_t kMaxJoints = 128; // igual a MAX_JOINTS nos shaders

    std::vector<Joint> joints;
    std::vector<int> order;     // pais antes dos filhos
    glm::mat4 root{1.0f};       // transformação acima das juntas raiz (ex.: nó "Armature")

    bool empty() const { return joints.empty(); }
    int find(std::string_view name) const;
    std::vector<JointPose> restPose() const;
};

enum class Interpolation { Step, Linear, CubicSpline };

struct AnimationChannel {
    enum class Path { Translation, Rotation, Scale };

    int joint = -1;
    Path path = Path::Translation;
    Interpolation interpolation = Interpolation::Linear;
    std::vector<float> times;
    // Translação/escala: xyz; rotação: quaternion xyzw. CubicSpline: só os valores (as
    // tangentes são descartadas na importação e a curva vira linear).
    std::vector<glm::vec4> values;
};

struct AnimationClip {
    std::string name;
    float duration = 0.0f;
    std::vector<AnimationChannel> channels;
};

// Pose do clipe no tempo `time` (em segundos), partindo de `pose` (normalmente a de
// descanso): juntas sem curva mantêm o valor de entrada.
void sampleClip(const AnimationClip& clip, float time, std::span<JointPose> pose);

// Mistura de duas poses (t = 0 -> a, t = 1 -> b), com slerp nas rotações.
void blendPoses(std::span<const JointPose> a, std::span<const JointPose> b, float t,
                std::span<JointPose> out);

// Matrizes finais de skinning (global * inverseBind), uma por junta.
void computeSkinMatrices(const Skeleton& skeleton, std::span<const JointPose> pose,
                         std::vector<glm::mat4>& out);

// Acha um clipe pelo nome sem diferenciar maiúsculas, aceitando nomes com prefixo
// ("Armature|Run" combina com "run"). -1 se não achar.
int findClip(std::span<const AnimationClip> clips, std::string_view name);

} // namespace izi
