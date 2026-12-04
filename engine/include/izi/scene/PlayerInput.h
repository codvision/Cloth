#pragma once

namespace izi {

// Intenções do jogador, independentes do dispositivo (teclado, controle, testes, replays).
struct PlayerInput {
    float moveX = 0.0f;       // -1 esquerda .. +1 direita
    bool jumpPressed = false; // apertou neste quadro
    bool jumpHeld = false;    // está segurando
};

} // namespace izi
