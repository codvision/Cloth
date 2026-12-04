#pragma once

#include <glm/vec2.hpp>

#include <string>

struct SDL_Window;

namespace cloth {

class Window {
public:
    Window(const std::string& title, int width, int height);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    SDL_Window* handle() const { return handle_; }
    glm::ivec2 sizeInPixels() const;

private:
    SDL_Window* handle_ = nullptr;
};

} // namespace cloth
