#include "izi/render/RenderDevice.h"

#include "izi/core/Log.h"
#include "izi/geometry/Primitives.h"
#include "izi/platform/Window.h"

#include <SDL3/SDL.h>

#include <stdexcept>
#include <string>

namespace izi {

namespace {
[[noreturn]] void fail(const std::string& what) {
    throw std::runtime_error(what + ": " + SDL_GetError());
}
} // namespace

RenderDevice::RenderDevice(Window& window, bool vsync) : window_(window) {
#ifdef NDEBUG
    constexpr bool debugMode = false;
#else
    constexpr bool debugMode = true; // validação do Vulkan, se estiver instalada
#endif
    device_ = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, debugMode, nullptr);
    if (!device_) {
        fail("SDL_CreateGPUDevice");
    }
    if (!SDL_ClaimWindowForGPUDevice(device_, window_.handle())) {
        SDL_DestroyGPUDevice(device_);
        fail("SDL_ClaimWindowForGPUDevice");
    }
    SDL_SetGPUSwapchainParameters(device_, window_.handle(), SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                  vsync ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE);

    const bool d32 = SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                                  SDL_GPU_TEXTURETYPE_2D,
                                                  SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    depthFormat_ = d32 ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT : SDL_GPU_TEXTUREFORMAT_D16_UNORM;

    meshes_ = std::make_unique<MeshLibrary>(device_);
    meshes_->add("cube", primitives::cube());
    meshes_->add("sphere", primitives::sphere());
    meshes_->add("plane", primitives::plane());
    meshes_->add("cylinder", primitives::cylinder());

    log::info("GPU pronta: backend {}", backendName());
}

RenderDevice::~RenderDevice() {
    waitIdle();
    meshes_.reset();
    SDL_ReleaseWindowFromGPUDevice(device_, window_.handle());
    SDL_DestroyGPUDevice(device_);
}

const char* RenderDevice::backendName() const {
    return SDL_GetGPUDeviceDriver(device_);
}

SDL_GPUTextureFormat RenderDevice::colorFormat() const {
    return SDL_GetGPUSwapchainTextureFormat(device_, window_.handle());
}

SDL_GPUShader* RenderDevice::loadShader(const char* fileName, SDL_GPUShaderStage stage,
                                        std::uint32_t uniformBuffers,
                                        std::uint32_t samplers) const {
    const char* base = SDL_GetBasePath();
    const std::string path = std::string(base ? base : "") + "shaders/" + fileName;

    size_t size = 0;
    void* code = SDL_LoadFile(path.c_str(), &size);
    if (!code) {
        fail("Não foi possível ler o shader " + path);
    }

    SDL_GPUShaderCreateInfo info{};
    info.code_size = size;
    info.code = static_cast<const Uint8*>(code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    info.num_uniform_buffers = uniformBuffers;
    info.num_samplers = samplers;

    SDL_GPUShader* shader = SDL_CreateGPUShader(device_, &info);
    SDL_free(code);
    if (!shader) {
        fail(std::string("SDL_CreateGPUShader(") + fileName + ")");
    }
    return shader;
}

void RenderDevice::waitIdle() const {
    if (device_) {
        SDL_WaitForGPUIdle(device_);
    }
}

} // namespace izi
