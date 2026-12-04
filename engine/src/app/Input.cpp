#include "izi/app/Input.h"

#include <SDL3/SDL_events.h>

namespace izi {

void Input::beginFrame() {
    previous_ = current_;
}

void Input::handleEvent(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode < SDL_SCANCODE_COUNT) {
            current_[event.key.scancode] = event.key.down;
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        current_.fill(false); // evita teclas "presas" ao trocar de janela
        break;
    default:
        break;
    }
}

PlayerInput Input::playerInput() const {
    PlayerInput input;
    const bool right = down(SDL_SCANCODE_D) || down(SDL_SCANCODE_RIGHT);
    const bool left = down(SDL_SCANCODE_A) || down(SDL_SCANCODE_LEFT);
    input.moveX = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);
    input.jumpPressed =
        pressed(SDL_SCANCODE_SPACE) || pressed(SDL_SCANCODE_W) || pressed(SDL_SCANCODE_UP);
    input.jumpHeld = down(SDL_SCANCODE_SPACE) || down(SDL_SCANCODE_W) || down(SDL_SCANCODE_UP);
    return input;
}

} // namespace izi
