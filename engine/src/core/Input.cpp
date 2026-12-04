#include "cloth/core/Input.h"

#include <SDL3/SDL_events.h>

namespace cloth {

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
        // Evita teclas "presas" quando a janela perde o foco.
        current_.fill(false);
        break;
    default:
        break;
    }
}

} // namespace cloth
