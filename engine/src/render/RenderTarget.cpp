#include "izi/render/RenderTarget.h"

#include "izi/core/Assert.h"
#include "izi/render/RenderDevice.h"

#include <glm/common.hpp>

#include <stdexcept>
#include <string>

namespace izi {

RenderTarget::RenderTarget(RenderDevice& device, Kind kind) : device_(device), kind_(kind) {}

RenderTarget::~RenderTarget() {
    release();
}

float RenderTarget::aspect() const {
    return size_.y == 0 ? 1.0f : static_cast<float>(size_.x) / static_cast<float>(size_.y);
}

void RenderTarget::release() {
    if (kind_ == Kind::Offscreen && color_) {
        SDL_ReleaseGPUTexture(device_.handle(), color_);
    }
    if (depth_) {
        SDL_ReleaseGPUTexture(device_.handle(), depth_);
    }
    color_ = nullptr;
    depth_ = nullptr;
}

void RenderTarget::createDepth() {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = device_.depthFormat();
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.width = size_.x;
    info.height = size_.y;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    depth_ = SDL_CreateGPUTexture(device_.handle(), &info);
    if (!depth_) {
        throw std::runtime_error(std::string("Falha ao criar textura de profundidade: ") +
                                 SDL_GetError());
    }
}

void RenderTarget::resize(glm::uvec2 size) {
    IZI_ASSERT(kind_ == Kind::Offscreen, "resize() é só para alvos offscreen");
    size = glm::max(size, glm::uvec2(1));
    if (color_ && size == size_) {
        return;
    }
    release();
    size_ = size;

    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = device_.colorFormat();
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = size_.x;
    info.height = size_.y;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    color_ = SDL_CreateGPUTexture(device_.handle(), &info);
    if (!color_) {
        throw std::runtime_error(std::string("Falha ao criar textura de cor: ") + SDL_GetError());
    }
    createDepth();
}

void RenderTarget::useSwapchain(SDL_GPUTexture* texture, glm::uvec2 size) {
    IZI_ASSERT(kind_ == Kind::Swapchain, "useSwapchain() é só para alvos de swapchain");
    color_ = texture;
    if (!depth_ || size != size_) {
        if (depth_) {
            SDL_ReleaseGPUTexture(device_.handle(), depth_);
            depth_ = nullptr;
        }
        size_ = glm::max(size, glm::uvec2(1));
        createDepth();
    }
}

} // namespace izi
