#include "izi/scene/AnimationGraph.h"

#include <algorithm>
#include <cmath>

namespace izi {

const char* animParamTypeKey(AnimParamType type) {
    switch (type) {
    case AnimParamType::Number: return "number";
    case AnimParamType::Bool: return "bool";
    case AnimParamType::Trigger: return "trigger";
    }
    return "number";
}

const char* animParamTypeLabel(AnimParamType type) {
    switch (type) {
    case AnimParamType::Number: return "Número";
    case AnimParamType::Bool: return "Sim/não";
    case AnimParamType::Trigger: return "Gatilho";
    }
    return "Número";
}

const char* animCompareKey(AnimCompare compare) {
    switch (compare) {
    case AnimCompare::Greater: return "greater";
    case AnimCompare::Less: return "less";
    case AnimCompare::Equal: return "equal";
    case AnimCompare::NotEqual: return "notEqual";
    case AnimCompare::IsTrue: return "true";
    case AnimCompare::IsFalse: return "false";
    }
    return "greater";
}

const char* animCompareLabel(AnimCompare compare) {
    switch (compare) {
    case AnimCompare::Greater: return ">";
    case AnimCompare::Less: return "<";
    case AnimCompare::Equal: return "=";
    case AnimCompare::NotEqual: return "≠";
    case AnimCompare::IsTrue: return "é sim";
    case AnimCompare::IsFalse: return "é não";
    }
    return ">";
}

bool animCompareUsesValue(AnimCompare compare) {
    return compare != AnimCompare::IsTrue && compare != AnimCompare::IsFalse;
}

const AnimStateNode* AnimationGraph::findState(std::string_view name) const {
    for (const AnimStateNode& state : states) {
        if (state.name == name) {
            return &state;
        }
    }
    return nullptr;
}

const AnimParam* AnimationGraph::findParam(std::string_view name) const {
    for (const AnimParam& param : params) {
        if (param.name == name) {
            return &param;
        }
    }
    return nullptr;
}

const AnimStateNode* AnimationGraph::entryState() const {
    if (const AnimStateNode* state = findState(entry)) {
        return state;
    }
    return states.empty() ? nullptr : &states.front();
}

AnimationGraph AnimationGraph::characterDefault(const std::string& idle, const std::string& run,
                                                const std::string& jump, const std::string& fall, float crossfade) {
    AnimationGraph graph;
    graph.enabled = true;
    graph.entry = "Parado";
    // Em coluna, à direita de "Qualquer estado" (-220, 0): as setas abrem em leque.
    graph.states = {
        {"Parado", idle, 1.0f, true, "", {0.0f, -108.0f}},
        {"Correndo", run, 1.0f, true, kParamPace, {0.0f, -36.0f}},
        {"Pulando", jump, 1.0f, false, "", {0.0f, 36.0f}},
        {"Caindo", fall, 1.0f, true, "", {0.0f, 108.0f}},
    };
    // De qualquer estado, na ordem: no ar subindo, no ar caindo, no chão correndo, parado.
    const auto any = [&](const char* to, std::vector<AnimCondition> conditions) {
        AnimTransition transition;
        transition.to = to;
        transition.conditions = std::move(conditions);
        transition.crossfade = crossfade;
        graph.transitions.push_back(std::move(transition));
    };
    any("Pulando", {{kParamGrounded, AnimCompare::IsFalse, 0.0f}, {kParamVerticalSpeed, AnimCompare::Greater, 0.0f}});
    any("Caindo", {{kParamGrounded, AnimCompare::IsFalse, 0.0f}, {kParamVerticalSpeed, AnimCompare::Less, 0.0f}});
    any("Correndo", {{kParamGrounded, AnimCompare::IsTrue, 0.0f}, {kParamSpeed, AnimCompare::Greater, 0.3f}});
    any("Parado", {{kParamGrounded, AnimCompare::IsTrue, 0.0f}, {kParamSpeed, AnimCompare::Less, 0.3f}});
    return graph;
}

bool animConditionHolds(const AnimCondition& condition, const AnimParamValues& values) {
    const auto it = values.find(condition.param);
    const float value = it != values.end() ? it->second : 0.0f;
    switch (condition.compare) {
    case AnimCompare::Greater: return value > condition.value;
    case AnimCompare::Less: return value < condition.value;
    case AnimCompare::Equal: return std::abs(value - condition.value) < 1e-4f;
    case AnimCompare::NotEqual: return std::abs(value - condition.value) >= 1e-4f;
    case AnimCompare::IsTrue: return value > 0.5f;
    case AnimCompare::IsFalse: return value <= 0.5f;
    }
    return false;
}

int pickAnimTransition(const AnimationGraph& graph, std::string_view current, const AnimParamValues& values,
                       float normalizedTime) {
    for (std::size_t i = 0; i < graph.transitions.size(); ++i) {
        const AnimTransition& transition = graph.transitions[i];
        const bool fromAny = transition.from == kAnyState;
        if (!fromAny && transition.from != current) {
            continue;
        }
        if (transition.to == current && fromAny) {
            continue; // "qualquer estado" não reentra no próprio estado a cada quadro
        }
        if (!graph.findState(transition.to)) {
            continue;
        }
        if (transition.exitTime > 0.0f && (normalizedTime < 0.0f || normalizedTime < transition.exitTime)) {
            continue;
        }
        const bool holds = std::all_of(transition.conditions.begin(), transition.conditions.end(),
                                       [&](const AnimCondition& c) { return animConditionHolds(c, values); });
        if (holds) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void collectAnimEvents(const AnimationGraph& graph, std::string_view clip, float from, float to, float duration,
                       bool loop, std::vector<std::string>& out) {
    if (to <= from) {
        return;
    }
    for (const AnimEvent& event : graph.events) {
        if (event.clip != clip || event.name.empty()) {
            continue;
        }
        const float at = std::max(event.time, 0.0f);
        if (duration <= 0.0f) {
            if (at > from && at <= to) {
                out.push_back(event.name);
            }
            continue;
        }
        if (at > duration) {
            continue;
        }
        if (!loop) {
            const float end = std::min(to, duration);
            if (at > from && at <= end) {
                out.push_back(event.name);
            }
            continue;
        }
        // Cada volta k toca o evento em k * duração + at.
        // Em double e limitado: clipe curtíssimo com tempo grande não estoura o long long.
        const double turns = std::clamp(std::floor((static_cast<double>(from) - at) / duration), -1.0e15, 1.0e15);
        const auto first = static_cast<long long>(std::isfinite(turns) ? turns : 0.0) + 1;
        for (long long k = std::max(first, 0LL); static_cast<float>(k) * duration + at <= to; ++k) {
            const float t = static_cast<float>(k) * duration + at;
            if (t > from) {
                out.push_back(event.name);
            }
            if (k - first > 64) {
                break; // passo enorme: não inunda o script
            }
        }
    }
}

} // namespace izi
