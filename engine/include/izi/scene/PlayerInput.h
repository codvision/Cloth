#pragma once

namespace izi {

// Intenções do jogador, independentes do dispositivo (teclado, controle, testes, replays).
struct PlayerInput {
    float moveX = 0.0f;       // -1 esquerda .. +1 direita
    float moveY = 0.0f;       // -1 baixo .. +1 cima (analógico; no teclado, S/↓ = baixo)
    bool jumpPressed = false; // apertou neste quadro
    bool jumpHeld = false;    // está segurando
    bool actionPressed = false; // ação/interagir (E, botão Oeste do controle)
    bool actionHeld = false;
};

} // namespace izi
