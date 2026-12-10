#pragma once

#include <glm/vec2.hpp>

struct SDL_GPUTexture;

namespace izi {

class RenderDevice;

// Imagem final onde uma cena é desenhada (já com tonemapping, no formato da tela).
//  - Offscreen: cria a própria textura (ex.: viewport do editor, que a exibe na interface).
//  - Swapchain: usa a imagem da janela a cada quadro (ex.: o jogo em tela cheia).
// Profundidade, HDR e bloom são buffers internos do SceneRenderer.
class RenderTarget {
public:
    enum class Kind { Offscreen, Swapchain };

    RenderTarget(RenderDevice& device, Kind kind);
    ~RenderTarget();

    RenderTarget(const RenderTarget&) = delete;
    RenderTarget& operator=(const RenderTarget&) = delete;

    void resize(glm::uvec2 size);                               // só Offscreen
    void useSwapchain(SDL_GPUTexture* texture, glm::uvec2 size); // só Swapchain

    SDL_GPUTexture* color() const { return color_; }
    glm::uvec2 size() const { return size_; }
    Kind kind() const { return kind_; }
    float aspect() const;

private:
    void release();

    RenderDevice& device_;
    Kind kind_;
    SDL_GPUTexture* color_ = nullptr;
    glm::uvec2 size_{0};
};

} // namespace izi
