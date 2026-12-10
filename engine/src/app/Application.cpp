#include "izi/app/Application.h"

#include "izi/audio/AudioDevice.h"
#include "izi/core/Log.h"
#include "izi/core/Profiler.h"
#include "izi/platform/Window.h"
#include "izi/render/RenderDevice.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <exception>

namespace izi {

namespace {

void SDLCALL forwardSdlLog(void*, int, SDL_LogPriority priority, const char* message) {
    switch (priority) {
    case SDL_LOG_PRIORITY_CRITICAL:
    case SDL_LOG_PRIORITY_ERROR: log::error("[SDL] {}", message); break;
    case SDL_LOG_PRIORITY_WARN:  log::warn("[SDL] {}", message); break;
    default:                     log::trace("[SDL] {}", message); break;
    }
}

} // namespace

Application::Application(AppConfig config) : config_(std::move(config)) {}

Application::~Application() {
    shutdown();
}

Layer& Application::pushLayer(std::unique_ptr<Layer> layer) {
    layer->app_ = this;
    layers_.push_back(std::move(layer));
    layers_.back()->onAttach();
    return *layers_.back();
}

int Application::run() {
    SDL_SetLogOutputFunction(forwardSdlLog, nullptr);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        log::error("SDL_Init falhou: {}", SDL_GetError());
        return 1;
    }
    sdlInitialized_ = true;
    // Controles são opcionais: sem eles a engine continua funcionando.
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        log::warn("Controles indisponíveis: {}", SDL_GetError());
    }

    int exitCode = 0;
    try {
        window_ = std::make_unique<Window>(
            Window::Config{config_.title, config_.width, config_.height, config_.maximized, config_.fullscreen});
        renderDevice_ = std::make_unique<RenderDevice>(*window_, config_.vsync);
        audio_ = std::make_unique<AudioDevice>();
        onInit();
        mainLoop();
    } catch (const std::exception& e) {
        log::error("Erro fatal: {}", e.what());
        exitCode = 1;
    }
    shutdown();
    return exitCode;
}

void Application::requestQuit() {
    bool allowed = true;
    for (auto& layer : layers_) {
        allowed = layer->onQuitRequested() && allowed;
    }
    if (allowed) {
        running_ = false;
    }
}

void Application::quit() {
    running_ = false;
}

void Application::mainLoop() {
    const double fixedDt = 1.0 / config_.fixedUpdateHz;
    const double frequency = static_cast<double>(SDL_GetPerformanceFrequency());
    Uint64 previous = SDL_GetPerformanceCounter();
    double accumulator = 0.0;

    running_ = true;
    while (running_) {
        profiler::beginFrame();
        input_.beginFrame();
        SDL_Event event;
        profiler::beginZone("Eventos");
        while (SDL_PollEvent(&event)) {
            input_.handleEvent(event);
            for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
                if ((*it)->onEvent(event)) {
                    break;
                }
            }
            if (event.type == SDL_EVENT_QUIT) {
                requestQuit();
            }
        }
        profiler::endZone();
        if (!running_) {
            break;
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        // Limita o dt para não entrar em "espiral da morte" após travadas ou breakpoints.
        const double frameDt = std::min(static_cast<double>(now - previous) / frequency, 0.25);
        previous = now;
        const auto dt = static_cast<float>(frameDt);

        {
            IZI_PROFILE("Atualizar");
            for (auto& layer : layers_) {
                layer->onUpdate(dt);
            }
        }

        accumulator += frameDt;
        while (accumulator >= fixedDt) {
            IZI_PROFILE("Passo fixo");
            for (auto& layer : layers_) {
                layer->onFixedUpdate(static_cast<float>(fixedDt));
            }
            accumulator -= fixedDt;
        }

        const auto alpha = static_cast<float>(accumulator / fixedDt);
        {
            IZI_PROFILE("Atualizar (fim)");
            for (auto& layer : layers_) {
                layer->onLateUpdate(dt, alpha);
            }
        }

        renderFrame();
    }
}

void Application::renderFrame() {
    SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(renderDevice_->handle());
    if (!commandBuffer) {
        log::error("SDL_AcquireGPUCommandBuffer: {}", SDL_GetError());
        return;
    }

    FrameContext frame;
    frame.commandBuffer = commandBuffer;
    Uint32 width = 0;
    Uint32 height = 0;
    {
        // Fica aqui enquanto a GPU termina quadros anteriores ou espera o vsync.
        IZI_PROFILE("Esperar GPU e vsync");
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(commandBuffer, window_->handle(), &frame.swapchain,
                                                   &width, &height)) {
            log::error("SDL_WaitAndAcquireGPUSwapchainTexture: {}", SDL_GetError());
        }
    }
    frame.swapchainSize = {width, height};

    if (frame.swapchain) {
        IZI_PROFILE("Desenhar");
        for (auto& layer : layers_) {
            layer->onRender(frame);
        }
    }
    {
        IZI_PROFILE("Enviar à GPU");
        SDL_SubmitGPUCommandBuffer(commandBuffer);
    }

    if (!frame.swapchain) {
        SDL_Delay(16); // janela minimizada: não gasta CPU à toa
    }
}

void Application::shutdown() {
    if (renderDevice_) {
        renderDevice_->waitIdle();
    }
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        try {
            (*it)->onDetach();
        } catch (const std::exception& e) {
            log::error("Erro ao remover a camada '{}': {}", (*it)->name(), e.what());
        }
    }
    const bool hadLayers = !layers_.empty();
    layers_.clear();
    if (hadLayers || renderDevice_) {
        onShutdown();
    }
    audio_.reset();
    renderDevice_.reset();
    window_.reset();
    if (sdlInitialized_) {
        input_.closeGamepads();
        SDL_Quit();
        sdlInitialized_ = false;
    }
}

} // namespace izi
