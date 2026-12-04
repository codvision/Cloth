#pragma once

#include "izi/render/MeshLibrary.h"

#include <SDL3/SDL_gpu.h>

#include <cstdint>
#include <memory>

namespace izi {

class Window;

// Dono do dispositivo de GPU (SDL3 GPU: Vulkan no Linux, D3D12 no Windows),
// do swapchain da janela e dos recursos compartilhados (malhas).
class RenderDevice {
public:
    RenderDevice(Window& window, bool vsync);
    ~RenderDevice();

    RenderDevice(const RenderDevice&) = delete;
    RenderDevice& operator=(const RenderDevice&) = delete;

    SDL_GPUDevice* handle() const { return device_; }
    Window& window() const { return window_; }
    const char* backendName() const;

    SDL_GPUTextureFormat colorFormat() const; // formato do swapchain (e dos alvos de cor)
    SDL_GPUTextureFormat depthFormat() const { return depthFormat_; }

    // Carrega <pasta do executável>/shaders/<fileName> (SPIR-V).
    SDL_GPUShader* loadShader(const char* fileName, SDL_GPUShaderStage stage,
                              std::uint32_t uniformBuffers, std::uint32_t samplers = 0) const;

    MeshLibrary& meshes() { return *meshes_; }
    const MeshLibrary& meshes() const { return *meshes_; }

    void waitIdle() const;

private:
    Window& window_;
    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUTextureFormat depthFormat_ = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    std::unique_ptr<MeshLibrary> meshes_;
};

} // namespace izi
