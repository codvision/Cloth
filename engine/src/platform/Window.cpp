#include "cloth/platform/Window.h"

#include <SDL3/SDL.h>

#include <stdexcept>

namespace cloth {

Window::Window(const std::string& title, int width, int height) {
    handle_ = SDL_CreateWindow(title.c_str(), width, height,
                               SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!handle_) {
        throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
    }
}

Window::~Window() {
    SDL_DestroyWindow(handle_);
}

glm::ivec2 Window::sizeInPixels() const {
    glm::ivec2 size{0};
    SDL_GetWindowSizeInPixels(handle_, &size.x, &size.y);
    return size;
}

} // namespace cloth
