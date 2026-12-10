#pragma once

#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <functional>
#include <optional>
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

// Matrizes globais (espaço do modelo, com Skeleton::root), uma por junta.
void computeGlobalMatrices(const Skeleton& skeleton, std::span<const JointPose> pose, std::vector<glm::mat4>& out);

// ---------------------------------------------------------------------------
// IK de duas juntas (perna: coxa -> canela -> pé; braço: braço -> antebraço -> mão)
// ---------------------------------------------------------------------------
struct LimbChain {
    int upper = -1;            // coxa
    int lower = -1;            // canela
    glm::vec3 endLocal{0.0f};  // ponta (tornozelo) no espaço da junta de baixo
    bool valid() const { return upper >= 0 && lower >= 0; }
};

// Perna esquerda ou direita. `foot` é o nome da junta do pé (vazio = procura "foot"/"pe"
// com "left"/"l"/"esquerdo"). Sem pé, aceita uma canela ("shin", "calf", "canela") e
// usa uma ponta virtual que continua a direção da coxa, com o mesmo comprimento.
LimbChain findLegChain(const Skeleton& skeleton, std::string_view foot, bool left);

// Gira `upper` e `lower` em `pose` para a ponta chegar em `target` (espaço do modelo).
// O joelho continua dobrando para o mesmo lado. Alvo longe demais: estica até onde dá.
void solveTwoBoneIK(const Skeleton& skeleton, std::span<JointPose> pose, const LimbChain& chain,
                    const glm::vec3& target);

// IK de pés no chão. Estado suavizado entre quadros, um por entidade.
struct FootIKState {
    float left = 0.0f;   // altura do chão sob cada pé, relativa à origem (m)
    float right = 0.0f;
    float pelvis = 0.0f; // quanto o corpo desce (<= 0)
    bool ready = false;
};

// Altura do chão (z do mundo) entre `from` e `to` (de cima para baixo), ou nada.
using GroundProbe = std::function<std::optional<float>(const glm::vec3& from, const glm::vec3& to)>;

// Ajusta as pernas de `pose` para os pés apoiarem no chão achado por `ground`.
// `modelToWorld` leva o espaço do modelo ao mundo (Z para cima); a origem dele é o plano
// dos pés. Com `active` falso (no ar), tudo volta suavemente a zero. Devolve quanto
// descer o modelo no mundo (somar ao Z da matriz de desenho).
float applyFootIK(const Skeleton& skeleton, std::span<JointPose> pose, const glm::mat4& modelToWorld,
                  const LimbChain& left, const LimbChain& right, float maxStep, bool active,
                  const GroundProbe& ground, FootIKState& state, float dt);

// Acha um clipe pelo nome sem diferenciar maiúsculas, aceitando nomes com prefixo
// ("Armature|Run" combina com "run"). -1 se não achar.
int findClip(std::span<const AnimationClip> clips, std::string_view name);

} // namespace izi
