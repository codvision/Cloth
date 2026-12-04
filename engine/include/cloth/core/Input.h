#pragma once

#include <SDL3/SDL_scancode.h>

#include <array>

union SDL_Event;

namespace cloth {

using Key = SDL_Scancode;

// Estado do teclado. Os "pressed/released" valem por um frame.
class Input {
public:
    void beginFrame();
    void handleEvent(const SDL_Event& event);

    bool down(Key key) const { return current_[key]; }
    bool pressed(Key key) const { return current_[key] && !previous_[key]; }
    bool released(Key key) const { return !current_[key] && previous_[key]; }

private:
    std::array<bool, SDL_SCANCODE_COUNT> current_{};
    std::array<bool, SDL_SCANCODE_COUNT> previous_{};
};

} // namespace cloth
