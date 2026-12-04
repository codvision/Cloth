#include "cloth/core/Application.h"

#include "cloth/core/Log.h"
#include "cloth/platform/Window.h"
#include "cloth/render/Renderer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <exception>
#include <utility>

namespace cloth {

Application::Application(AppConfig config) : config_(std::move(config)) {}

Application::~Application() = default;

int Application::run() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        log::error("SDL_Init falhou: {}", SDL_GetError());
        return 1;
    }

    int exitCode = 0;
    try {
        window_ = std::make_unique<Window>(config_.title, config_.width, config_.height);
        renderer_ = std::make_unique<Renderer>(*window_);
        onInit();
        mainLoop();
        onShutdown();
    } catch (const std::exception& e) {
        log::error("Erro fatal: {}", e.what());
        exitCode = 1;
    }

    // O renderer precisa morrer antes da janela.
    renderer_.reset();
    window_.reset();
    SDL_Quit();
    return exitCode;
}

void Application::mainLoop() {
    const double fixedDt = 1.0 / config_.fixedUpdateHz;
    const double frequency = static_cast<double>(SDL_GetPerformanceFrequency());
    Uint64 previous = SDL_GetPerformanceCounter();
    double accumulator = 0.0;

    running_ = true;
    while (running_) {
        input_.beginFrame();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running_ = false;
            }
            input_.handleEvent(event);
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        // Limita o dt para não entrar em "espiral da morte" após travadas/breakpoints.
        const double frameDt = std::min(static_cast<double>(now - previous) / frequency, 0.25);
        previous = now;

        onUpdate(static_cast<float>(frameDt));

        accumulator += frameDt;
        while (accumulator >= fixedDt) {
            onFixedUpdate(static_cast<float>(fixedDt));
            accumulator -= fixedDt;
        }

        const float alpha = static_cast<float>(accumulator / fixedDt);
        onLateUpdate(static_cast<float>(frameDt), alpha);
        onRender(alpha);
    }
}

} // namespace cloth
