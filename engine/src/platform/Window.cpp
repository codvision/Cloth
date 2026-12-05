#include "izi/platform/Window.h"

#include <SDL3/SDL.h>

#include <stdexcept>

namespace izi {

Window::Window(const Config& config) {
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (config.maximized) {
        flags |= SDL_WINDOW_MAXIMIZED;
    }
    if (config.fullscreen) {
        flags |= SDL_WINDOW_FULLSCREEN; // sem modo definido: tela cheia "da área de trabalho"
    }
    handle_ = SDL_CreateWindow(config.title.c_str(), config.width, config.height, flags);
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

float Window::contentScale() const {
    const float scale = SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(handle_));
    return scale > 0.0f ? scale : 1.0f;
}

void Window::setTitle(const std::string& title) {
    SDL_SetWindowTitle(handle_, title.c_str());
}

void Window::setFullscreen(bool fullscreen) {
    SDL_SetWindowFullscreen(handle_, fullscreen);
}

bool Window::isFullscreen() const {
    return (SDL_GetWindowFlags(handle_) & SDL_WINDOW_FULLSCREEN) != 0;
}

} // namespace izi
