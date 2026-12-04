#pragma once

#include "izi/scene/PlayerInput.h"

#include <SDL3/SDL_scancode.h>

#include <array>

union SDL_Event;

namespace izi {

using Key = SDL_Scancode;

// Estado do teclado. pressed/released valem por um quadro.
class Input {
public:
    void beginFrame();
    void handleEvent(const SDL_Event& event);

    bool down(Key key) const { return current_[key]; }
    bool pressed(Key key) const { return current_[key] && !previous_[key]; }
    bool released(Key key) const { return !current_[key] && previous_[key]; }

    // Mapeamento padrão: A/D ou setas para andar; Espaço, W ou seta para cima para pular.
    PlayerInput playerInput() const;

private:
    std::array<bool, SDL_SCANCODE_COUNT> current_{};
    std::array<bool, SDL_SCANCODE_COUNT> previous_{};
};

} // namespace izi
