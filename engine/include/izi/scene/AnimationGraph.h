#pragma once

// Máquina de estados de animação: estados (cada um toca um clipe), transições com
// condições sobre parâmetros e eventos marcados nos clipes. Os dados ficam no
// AnimatorComponent e são salvos na cena; a avaliação é feita pelo AnimationSystem.
//
// Parâmetros vêm de três lugares:
//   - declarados no grafo (número, sim/não, gatilho), com valor inicial;
//   - automáticos, quando a entidade (ou um pai) é um personagem: velocidade (m/s no
//     chão), velocidadeVertical (m/s, positivo subindo), noChao (1/0) e ritmo
//     (velocidade / velocidade de corrida, entre 0,5 e 1,5: bom para a velocidade do
//     clipe de corrida);
//   - scripts: e:setAnimParam(nome, valor) e e:triggerAnim(nome).

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace izi {

enum class AnimParamType : std::uint8_t {
    Number,
    Bool,
    Trigger, // vale 1 até uma transição usá-lo; então volta a 0
};
const char* animParamTypeKey(AnimParamType type);   // "number", "bool", "trigger"
const char* animParamTypeLabel(AnimParamType type); // "Número", "Sim/não", "Gatilho"

enum class AnimCompare : std::uint8_t {
    Greater,  // >
    Less,     // <
    Equal,    // == (números: diferença menor que 0,0001)
    NotEqual, // !=
    IsTrue,   // sim / gatilho disparado
    IsFalse,  // não
};
const char* animCompareKey(AnimCompare compare);   // "greater", "less", "equal", "notEqual", "true", "false"
const char* animCompareLabel(AnimCompare compare); // ">", "<", "=", "≠", "é sim", "é não"
bool animCompareUsesValue(AnimCompare compare);

struct AnimParam {
    std::string name;
    AnimParamType type = AnimParamType::Number;
    float value = 0.0f; // valor inicial
};

struct AnimCondition {
    std::string param;
    AnimCompare compare = AnimCompare::Greater;
    float value = 0.0f;
};

struct AnimStateNode {
    std::string name;
    std::string clip;
    float speed = 1.0f;
    bool loop = true;
    std::string speedParam;   // multiplica a velocidade pelo parâmetro (vazio = não)
    glm::vec2 position{0.0f}; // posição no desenho do grafo (editor)
};

inline constexpr const char* kAnyState = "*";

struct AnimTransition {
    std::string from = kAnyState; // "*" = de qualquer estado
    std::string to;
    std::vector<AnimCondition> conditions{}; // todas precisam valer
    float crossfade = 0.15f;                 // segundos de mistura
    float exitTime = 0.0f; // > 0: só depois dessa fração do clipe (1 = no fim). 0 = a qualquer momento
};

// Evento no clipe: quando a animação passa por `time` (segundos), o script da entidade
// recebe onAnimationEvent(nome). Passos, golpes, sons sincronizados.
struct AnimEvent {
    std::string clip;
    float time = 0.0f;
    std::string name;
};

struct AnimationGraph {
    bool enabled = false;
    std::string entry; // estado inicial (vazio = o primeiro)
    std::vector<AnimParam> params{};
    std::vector<AnimStateNode> states{};
    std::vector<AnimTransition> transitions{};
    std::vector<AnimEvent> events{};

    const AnimStateNode* findState(std::string_view name) const;
    const AnimParam* findParam(std::string_view name) const;
    const AnimStateNode* entryState() const;

    // Parado / Correndo / Pulando / Caindo com os parâmetros automáticos do personagem:
    // o mesmo comportamento de "Seguir personagem", mas editável.
    static AnimationGraph characterDefault(const std::string& idle, const std::string& run,
                                           const std::string& jump, const std::string& fall,
                                           float crossfade);
};

// Nomes dos parâmetros automáticos do personagem.
inline constexpr const char* kParamSpeed = "velocidade";
inline constexpr const char* kParamVerticalSpeed = "velocidadeVertical";
inline constexpr const char* kParamGrounded = "noChao";
inline constexpr const char* kParamPace = "ritmo";
inline constexpr const char* kParamSprinting = "correndo"; // 1 com o comando de correr (Character)
inline constexpr const char* kBuiltinParams[] = {kParamSpeed, kParamVerticalSpeed, kParamGrounded, kParamPace,
                                                 kParamSprinting};

using AnimParamValues = std::unordered_map<std::string, float>;

bool animConditionHolds(const AnimCondition& condition, const AnimParamValues& values);

// Próxima transição a partir de `current` (índice em graph.transitions, -1 = fica).
// `normalizedTime` = tempo / duração do clipe atual; negativo se a duração é
// desconhecida (aí transições com tempo de saída não disparam).
int pickAnimTransition(const AnimationGraph& graph, std::string_view current, const AnimParamValues& values,
                       float normalizedTime);

// Eventos do `clip` entre os tempos `from` (exclusivo) e `to` (inclusivo), em segundos
// sem dar a volta (o tempo do animador só cresce). Com `loop`, cada volta dispara de
// novo; sem, o tempo para em `duration`. Duração <= 0: sem voltas.
void collectAnimEvents(const AnimationGraph& graph, std::string_view clip, float from, float to, float duration,
                       bool loop, std::vector<std::string>& out);

// Duração de um clipe da malha (segundos; negativo se não souber). A cena recebe isso
// do editor ou do player, que têm os modelos carregados.
using ClipDurationLookup = std::function<float(const std::string& mesh, const std::string& clip)>;

} // namespace izi
