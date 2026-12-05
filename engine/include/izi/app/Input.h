#pragma once

#include "izi/scene/PlayerInput.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>

#include <array>
#include <string>
#include <vector>

union SDL_Event;

namespace izi {

using Key = SDL_Scancode;
using GamepadButton = SDL_GamepadButton;
using GamepadAxis = SDL_GamepadAxis;

// Estado do teclado e dos controles. pressed/released valem por um quadro e vêm dos
// eventos: um toque rápido (apertar e soltar no mesmo quadro) não se perde.
// Vários controles podem estar ligados ao mesmo tempo: as consultas de controle respondem
// por qualquer um deles (bom para um jogo de um jogador).
class Input {
public:
    Input() = default;
    ~Input();
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;

    void beginFrame();
    void handleEvent(const SDL_Event& event);
    void closeGamepads(); // antes de SDL_Quit

    // ---- Teclado
    bool down(Key key) const { return current_[key]; }
    bool pressed(Key key) const { return pressedKeys_[key]; }
    bool released(Key key) const { return releasedKeys_[key]; }

    // ---- Controles
    bool hasGamepad() const { return !pads_.empty(); }
    std::string gamepadName() const; // do primeiro controle ligado
    bool down(GamepadButton button) const;
    bool pressed(GamepadButton button) const;
    // -1..1 com zona morta já aplicada (gatilhos: 0..1).
    float axis(GamepadAxis axis) const;

    static constexpr float kStickDeadZone = 0.2f;

    // Mapeamento padrão:
    //   teclado: A/D ou setas para andar; Espaço, W ou seta para cima para pular
    //   controle: analógico esquerdo ou direcional para andar; botão de baixo (A/Cruz) pula
    PlayerInput playerInput() const;

private:
    struct Pad {
        SDL_JoystickID id = 0;
        SDL_Gamepad* gamepad = nullptr;
        std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> current{};
        std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> pressed{};
        std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes{};
    };
    Pad* findPad(SDL_JoystickID id);

    std::array<bool, SDL_SCANCODE_COUNT> current_{};
    std::array<bool, SDL_SCANCODE_COUNT> pressedKeys_{};
    std::array<bool, SDL_SCANCODE_COUNT> releasedKeys_{};
    std::vector<Pad> pads_;
};

} // namespace izi
