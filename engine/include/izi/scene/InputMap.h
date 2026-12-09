#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace izi {

// Uma ação do jogo ("pular", "atacar") e o que a aciona. Os scripts perguntam pela ação,
// nunca pela tecla: assim o jogador pode trocar os controles sem mexer no jogo.
//
// Formato das ligações (texto, para ficar legível no arquivo do projeto):
//   "tecla:Space"   tecla pelo nome do SDL ("A", "Left", "Left Shift", "Return")
//   "botao:a"       botão do controle pelo nome do SDL (a = botão de baixo, x = da esquerda,
//                   dpup, start, leftshoulder...)
//   "eixo:leftx+"   metade de um eixo do controle (leftx-, lefty+, righttrigger+...)
struct InputAction {
    std::string name;  // usado nos scripts
    std::string label; // mostrado nas telas de controles
    std::vector<std::string> bindings;

    bool operator==(const InputAction&) const = default;
};

class InputMap {
public:
    // Ações que o personagem usa e que sempre existem (dá para trocar as teclas, não apagar).
    static constexpr std::string_view kRight = "direita";
    static constexpr std::string_view kLeft = "esquerda";
    static constexpr std::string_view kForward = "frente";
    static constexpr std::string_view kBack = "tras";
    static constexpr std::string_view kJump = "pular";
    static constexpr std::string_view kAction = "acao";

    std::vector<InputAction> actions;

    static InputMap defaults();
    static bool isBuiltin(std::string_view name);
    // Nome de ação aceito: letras minúsculas sem acento, números e "_", começando por letra.
    static bool validName(std::string_view name);
    // As ligações padrão de uma ação embutida (vazio para as outras).
    static std::vector<std::string> defaultBindings(std::string_view name);

    const InputAction* find(std::string_view name) const;
    InputAction* find(std::string_view name);

    // {"actions": [{"name", "label", "bindings": [...]}]}
    nlohmann::json toJson() const;
    // Lê o que houver e garante as ações embutidas (com as teclas padrão se faltarem).
    static InputMap fromJson(const nlohmann::json& j);

    // Preferências do jogador: só as ligações que diferem de `base`, por ação.
    nlohmann::json differencesFrom(const InputMap& base) const;
    // Aplica preferências salvas (ações que não existem mais são ignoradas).
    void applyPreferences(const nlohmann::json& preferences);

    bool operator==(const InputMap&) const = default;
};

} // namespace izi
