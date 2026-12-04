#pragma once

#include <glm/vec2.hpp>

#include <string>

union SDL_Event;
struct SDL_GPUCommandBuffer;
struct SDL_GPUTexture;

namespace izi {

class Application;

// Recursos de GPU do quadro atual.
struct FrameContext {
    SDL_GPUCommandBuffer* commandBuffer = nullptr;
    SDL_GPUTexture* swapchain = nullptr;
    glm::uvec2 swapchainSize{0};
};

// Uma camada da aplicação (o jogo, o editor, uma sobreposição de debug...).
// A aplicação chama as camadas na ordem em que foram adicionadas; eventos vão
// da última para a primeira e param na primeira que retornar true.
class Layer {
public:
    explicit Layer(std::string name) : name_(std::move(name)) {}
    virtual ~Layer();

    Layer(const Layer&) = delete;
    Layer& operator=(const Layer&) = delete;

    virtual void onAttach() {}
    virtual void onDetach() {}
    virtual bool onEvent(const SDL_Event& /*event*/) { return false; }
    virtual bool onQuitRequested() { return true; } // false cancela o fechamento

    virtual void onUpdate(float /*dt*/) {}               // intenções, passo variável
    virtual void onFixedUpdate(float /*dt*/) {}          // simulação, passo fixo
    virtual void onLateUpdate(float /*dt*/, float /*alpha*/) {} // câmera, interpolação
    virtual void onRender(FrameContext& /*frame*/) {}

    const std::string& name() const { return name_; }

protected:
    Application& app() const { return *app_; }

private:
    friend class Application;
    Application* app_ = nullptr;
    std::string name_;
};

} // namespace izi
