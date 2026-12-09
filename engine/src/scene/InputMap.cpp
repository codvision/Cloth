#include "izi/scene/InputMap.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>

namespace izi {

namespace {

struct Builtin {
    std::string_view name;
    std::string_view label;
    std::array<std::string_view, 4> bindings;
};

// Teclado: WASD e setas. Controle: analógico esquerdo e direcional; A/Cruz pula, X/Quadrado
// é a ação. No SDL o eixo Y do analógico cresce para baixo: "frente" é lefty-.
constexpr std::array<Builtin, 6> kBuiltins{{
    {InputMap::kRight, "Andar para a direita", {"tecla:D", "tecla:Right", "botao:dpright", "eixo:leftx+"}},
    {InputMap::kLeft, "Andar para a esquerda", {"tecla:A", "tecla:Left", "botao:dpleft", "eixo:leftx-"}},
    {InputMap::kForward, "Entrar na cena", {"tecla:W", "tecla:Up", "botao:dpup", "eixo:lefty-"}},
    {InputMap::kBack, "Voltar para a câmera", {"tecla:S", "tecla:Down", "botao:dpdown", "eixo:lefty+"}},
    {InputMap::kJump, "Pular", {"tecla:Space", "botao:a", "", ""}},
    {InputMap::kAction, "Ação / interagir", {"tecla:E", "botao:x", "", ""}},
}};

const Builtin* builtin(std::string_view name) {
    const auto it = std::find_if(kBuiltins.begin(), kBuiltins.end(), [&](const Builtin& b) { return b.name == name; });
    return it == kBuiltins.end() ? nullptr : &*it;
}

std::vector<std::string> readBindings(const nlohmann::json& j) {
    std::vector<std::string> out;
    if (j.is_array()) {
        for (const auto& item : j) {
            if (item.is_string() && !item.get_ref<const std::string&>().empty()) {
                const std::string& text = item.get_ref<const std::string&>();
                if (std::find(out.begin(), out.end(), text) == out.end()) {
                    out.push_back(text);
                }
            }
        }
    }
    return out;
}

} // namespace

std::vector<std::string> InputMap::defaultBindings(std::string_view name) {
    std::vector<std::string> out;
    if (const Builtin* b = builtin(name)) {
        for (std::string_view binding : b->bindings) {
            if (!binding.empty()) {
                out.emplace_back(binding);
            }
        }
    }
    return out;
}

InputMap InputMap::defaults() {
    InputMap map;
    for (const Builtin& b : kBuiltins) {
        map.actions.push_back({std::string(b.name), std::string(b.label), defaultBindings(b.name)});
    }
    return map;
}

bool InputMap::isBuiltin(std::string_view name) {
    return builtin(name) != nullptr;
}

bool InputMap::validName(std::string_view name) {
    if (name.empty() || name.size() > 40 || !(name[0] >= 'a' && name[0] <= 'z')) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    });
}

const InputAction* InputMap::find(std::string_view name) const {
    const auto it = std::find_if(actions.begin(), actions.end(), [&](const InputAction& a) { return a.name == name; });
    return it == actions.end() ? nullptr : &*it;
}

InputAction* InputMap::find(std::string_view name) {
    return const_cast<InputAction*>(std::as_const(*this).find(name));
}

nlohmann::json InputMap::toJson() const {
    nlohmann::json list = nlohmann::json::array();
    for (const InputAction& action : actions) {
        list.push_back({{"name", action.name}, {"label", action.label}, {"bindings", action.bindings}});
    }
    return {{"actions", std::move(list)}};
}

InputMap InputMap::fromJson(const nlohmann::json& j) {
    InputMap map;
    if (j.is_object() && j.contains("actions") && j["actions"].is_array()) {
        for (const auto& item : j["actions"]) {
            if (!item.is_object() || !item.contains("name") || !item["name"].is_string()) {
                continue;
            }
            InputAction action;
            action.name = item["name"].get<std::string>();
            if (!validName(action.name) || map.find(action.name)) {
                continue;
            }
            if (item.contains("label") && item["label"].is_string()) {
                action.label = item["label"].get<std::string>();
            }
            if (item.contains("bindings")) {
                action.bindings = readBindings(item["bindings"]);
            } else {
                action.bindings = defaultBindings(action.name);
            }
            if (action.label.empty()) {
                const Builtin* b = builtin(action.name);
                action.label = b ? std::string(b->label) : action.name;
            }
            map.actions.push_back(std::move(action));
        }
    }
    // As embutidas sempre existem, nas primeiras posições e na ordem padrão.
    std::vector<InputAction> ordered;
    for (const Builtin& b : kBuiltins) {
        if (const InputAction* found = map.find(b.name)) {
            ordered.push_back(*found);
        } else {
            ordered.push_back({std::string(b.name), std::string(b.label), defaultBindings(b.name)});
        }
    }
    for (InputAction& action : map.actions) {
        if (!isBuiltin(action.name)) {
            ordered.push_back(std::move(action));
        }
    }
    map.actions = std::move(ordered);
    return map;
}

nlohmann::json InputMap::differencesFrom(const InputMap& base) const {
    nlohmann::json out = nlohmann::json::object();
    for (const InputAction& action : actions) {
        const InputAction* original = base.find(action.name);
        if (!original || original->bindings != action.bindings) {
            out[action.name] = action.bindings;
        }
    }
    return out;
}

void InputMap::applyPreferences(const nlohmann::json& preferences) {
    if (!preferences.is_object()) {
        return;
    }
    for (auto it = preferences.begin(); it != preferences.end(); ++it) {
        if (InputAction* action = find(it.key()); action && it->is_array()) {
            action->bindings = readBindings(*it);
        }
    }
}

} // namespace izi
