#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace izi {

// Estado de uma ação do InputMap neste quadro.
struct ActionState {
    std::string name;
    float value = 0.0f;    // 0..1 (analógicos dão valores intermediários)
    bool held = false;     // está acionada
    bool pressed = false;  // começou neste quadro
    bool released = false; // terminou neste quadro
};

// Intenções do jogador, independentes do dispositivo (teclado, controle, testes, replays).
struct PlayerInput {
    // Relativos à câmera: X = direita da tela, Y = para dentro da cena (W/↑, analógico para cima).
    float moveX = 0.0f;       // -1 esquerda .. +1 direita
    float moveY = 0.0f;       // -1 para a câmera .. +1 para o fundo
    bool jumpPressed = false; // apertou neste quadro
    bool jumpHeld = false;    // está segurando
    bool actionPressed = false; // ação/interagir (E, botão Oeste do controle)
    bool actionHeld = false;

    // Todas as ações do mapa de controles (vazio em testes que só preenchem os campos acima).
    std::vector<ActionState> actions{};

    const ActionState* action(std::string_view name) const {
        for (const ActionState& state : actions) {
            if (state.name == name) {
                return &state;
            }
        }
        return nullptr;
    }
};

} // namespace izi
