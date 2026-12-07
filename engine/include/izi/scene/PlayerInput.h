#pragma once

namespace izi {

// Intenções do jogador, independentes do dispositivo (teclado, controle, testes, replays).
struct PlayerInput {
    // Relativos à câmera: X = direita da tela, Y = para dentro da cena (W/↑, analógico para cima).
    float moveX = 0.0f;       // -1 esquerda .. +1 direita
    float moveY = 0.0f;       // -1 para a câmera .. +1 para o fundo
    bool jumpPressed = false; // apertou neste quadro
    bool jumpHeld = false;    // está segurando
    bool actionPressed = false; // ação/interagir (E, botão Oeste do controle)
    bool actionHeld = false;
};

} // namespace izi
