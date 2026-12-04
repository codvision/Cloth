#pragma once

#include "cloth/core/Input.h"

#include <memory>
#include <string>

namespace cloth {

class Window;
class Renderer;

struct AppConfig {
    std::string title = "Cloth";
    int width = 1600;
    int height = 900;
    double fixedUpdateHz = 60.0;
};

// Base de um jogo. Ordem de cada frame:
//   1. eventos/input
//   2. onUpdate(dt)              -> ler input, decidir intenções (passo variável)
//   3. onFixedUpdate(fixedDt)    -> simulação/física, 0..N vezes (passo fixo)
//   4. onLateUpdate(dt, alpha)   -> câmera e o que depende do resultado da simulação
//   5. onRender(alpha)           -> desenho; alpha interpola entre passos fixos
class Application {
public:
    explicit Application(AppConfig config = {});
    virtual ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    int run();
    void quit() { running_ = false; }

protected:
    virtual void onInit() {}
    virtual void onUpdate(float /*dt*/) {}
    virtual void onFixedUpdate(float /*dt*/) {}
    virtual void onLateUpdate(float /*dt*/, float /*alpha*/) {}
    virtual void onRender(float /*alpha*/) {}
    virtual void onShutdown() {}

    Input& input() { return input_; }
    const Input& input() const { return input_; }
    Window& window() { return *window_; }
    Renderer& renderer() { return *renderer_; }
    const AppConfig& config() const { return config_; }

private:
    void mainLoop();

    AppConfig config_;
    Input input_;
    std::unique_ptr<Window> window_;
    std::unique_ptr<Renderer> renderer_;
    bool running_ = false;
};

} // namespace cloth
