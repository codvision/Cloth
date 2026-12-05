#pragma once

#include "izi/app/Input.h"
#include "izi/app/Layer.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace izi {

class Window;
class RenderDevice;
class AudioDevice;

struct AppConfig {
    std::string title = "IziEngine";
    int width = 1600;
    int height = 900;
    bool maximized = false;
    bool fullscreen = false;
    bool vsync = true;
    double fixedUpdateHz = 60.0;
};

// Dona da janela, da GPU e do loop principal. Um jogo ou ferramenta
// herda dela e adiciona camadas em onInit().
//
// Ordem de cada quadro:
//   eventos -> onUpdate -> onFixedUpdate (0..N) -> onLateUpdate -> onRender
class Application {
public:
    explicit Application(AppConfig config = {});
    virtual ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    int run();

    void requestQuit(); // pergunta às camadas (ex.: "salvar alterações?")
    void quit();        // encerra sem perguntar

    template <class T, class... Args>
    T& emplaceLayer(Args&&... args) {
        return static_cast<T&>(pushLayer(std::make_unique<T>(std::forward<Args>(args)...)));
    }
    Layer& pushLayer(std::unique_ptr<Layer> layer);

    Window& window() { return *window_; }
    RenderDevice& renderDevice() { return *renderDevice_; }
    AudioDevice& audio() { return *audio_; }
    Input& input() { return input_; }
    const Input& input() const { return input_; }
    const AppConfig& config() const { return config_; }

protected:
    virtual void onInit() {}
    virtual void onShutdown() {}

private:
    void mainLoop();
    void renderFrame();
    void shutdown();

    AppConfig config_;
    Input input_;
    std::unique_ptr<Window> window_;
    std::unique_ptr<RenderDevice> renderDevice_;
    std::unique_ptr<AudioDevice> audio_;
    std::vector<std::unique_ptr<Layer>> layers_;
    bool running_ = false;
    bool sdlInitialized_ = false;
};

} // namespace izi
