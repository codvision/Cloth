#pragma once

#include <glm/vec2.hpp>

struct SDL_GPUTexture;

namespace izi {

class RenderDevice;

// Onde uma cena é desenhada: cor + profundidade.
//  - Offscreen: cria a própria textura de cor (ex.: viewport do editor, que a exibe na interface).
//  - Swapchain: usa a imagem da janela a cada quadro (ex.: o jogo em tela cheia).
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
    SDL_GPUTexture* depth() const { return depth_; }
    glm::uvec2 size() const { return size_; }
    float aspect() const;

private:
    void createDepth();
    void release();

    RenderDevice& device_;
    Kind kind_;
    SDL_GPUTexture* color_ = nullptr;
    SDL_GPUTexture* depth_ = nullptr;
    glm::uvec2 size_{0};
};

} // namespace izi
