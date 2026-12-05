#pragma once

#include <glm/vec2.hpp>

#include <string>

struct SDL_Window;

namespace izi {

class Window {
public:
    struct Config {
        std::string title = "IziEngine";
        int width = 1600;
        int height = 900;
        bool maximized = false;
        bool fullscreen = false; // tela cheia sem borda, na resolução do monitor
    };

    explicit Window(const Config& config);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    SDL_Window* handle() const { return handle_; }
    glm::ivec2 sizeInPixels() const;
    float contentScale() const; // escala de interface do monitor (DPI), 1.0 = 100%
    void setTitle(const std::string& title);
    void setFullscreen(bool fullscreen);
    bool isFullscreen() const;

private:
    SDL_Window* handle_ = nullptr;
};

} // namespace izi
