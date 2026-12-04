#include "cloth/render/Renderer.h"

#include "cloth/core/Log.h"
#include "cloth/platform/Window.h"

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>

namespace cloth {

namespace {

[[noreturn]] void fail(const std::string& what) {
    throw std::runtime_error(what + ": " + SDL_GetError());
}

// Precisam bater com o layout std140 dos shaders em engine/shaders/.
struct DrawUniforms {
    glm::mat4 viewProj;
    glm::mat4 model;
    glm::mat4 normalMatrix;
    glm::vec4 color;
};

struct FrameUniforms {
    glm::vec4 sunDirection;
    glm::vec4 sunColor;
    glm::vec4 skyAmbient;
    glm::vec4 groundAmbient;
    glm::vec4 fogColor;
    glm::vec4 cameraPosition;
    glm::vec4 params; // x: densidade da névoa, y: início da névoa, z: exposição
};

// Mesmo tonemap (ACES aproximado) + gama do shader, para a cor de fundo
// combinar exatamente com a névoa no horizonte.
float toDisplay(float linear, float exposure) {
    const float x = linear * exposure;
    const float mapped = std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f),
                                    0.0f, 1.0f);
    return std::pow(mapped, 1.0f / 2.2f);
}

SDL_GPUShader* loadShader(SDL_GPUDevice* device, const char* file, SDL_GPUShaderStage stage,
                          Uint32 uniformBuffers) {
    const char* base = SDL_GetBasePath();
    const std::string path = std::string(base ? base : "") + "shaders/" + file;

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

    SDL_GPUShader* shader = SDL_CreateGPUShader(device, &info);
    SDL_free(code);
    if (!shader) {
        fail(std::string("SDL_CreateGPUShader(") + file + ")");
    }
    return shader;
}

} // namespace

Renderer::Renderer(Window& window) : window_(window) {
#ifdef NDEBUG
    constexpr bool debugMode = false;
#else
    constexpr bool debugMode = true;
#endif
    device_ = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, debugMode, nullptr);
    if (!device_) {
        fail("SDL_CreateGPUDevice");
    }
    log::info("GPU: backend '{}'", SDL_GetGPUDeviceDriver(device_));

    if (!SDL_ClaimWindowForGPUDevice(device_, window_.handle())) {
        fail("SDL_ClaimWindowForGPUDevice");
    }

    const bool d32 = SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                                  SDL_GPU_TEXTURETYPE_2D,
                                                  SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    depthFormat_ = d32 ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT : SDL_GPU_TEXTUREFORMAT_D16_UNORM;

    createPipeline();
}

Renderer::~Renderer() {
    if (!device_) {
        return;
    }
    SDL_WaitForGPUIdle(device_);
    for (GpuMesh& mesh : meshes_) {
        SDL_ReleaseGPUBuffer(device_, mesh.vertexBuffer);
        SDL_ReleaseGPUBuffer(device_, mesh.indexBuffer);
    }
    if (depthTexture_) {
        SDL_ReleaseGPUTexture(device_, depthTexture_);
    }
    if (pipeline_) {
        SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
    }
    SDL_ReleaseWindowFromGPUDevice(device_, window_.handle());
    SDL_DestroyGPUDevice(device_);
}

void Renderer::createPipeline() {
    // Convenção do SDL GPU para SPIR-V: uniforms de vértice no set 1, de fragmento no set 3.
    SDL_GPUShader* vs = loadShader(device_, "lit.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 1);
    SDL_GPUShader* fs = loadShader(device_, "lit.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);

    SDL_GPUColorTargetDescription colorTarget{};
    colorTarget.format = SDL_GetGPUSwapchainTextureFormat(device_, window_.handle());

    SDL_GPUVertexBufferDescription vertexBuffer{};
    vertexBuffer.slot = 0;
    vertexBuffer.pitch = sizeof(Vertex);
    vertexBuffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

    SDL_GPUVertexAttribute attributes[2]{};
    attributes[0].location = 0;
    attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[1].location = 1;
    attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    attributes[1].offset = offsetof(Vertex, normal);

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.vertex_input_state.vertex_buffer_descriptions = &vertexBuffer;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = 2;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    info.target_info.color_target_descriptions = &colorTarget;
    info.target_info.num_color_targets = 1;
    info.target_info.depth_stencil_format = static_cast<SDL_GPUTextureFormat>(depthFormat_);
    info.target_info.has_depth_stencil_target = true;

    pipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &info);
    SDL_ReleaseGPUShader(device_, vs);
    SDL_ReleaseGPUShader(device_, fs);
    if (!pipeline_) {
        fail("SDL_CreateGPUGraphicsPipeline");
    }
}

void Renderer::ensureDepthTarget(std::uint32_t width, std::uint32_t height) {
    if (depthTexture_ && width == depthWidth_ && height == depthHeight_) {
        return;
    }
    if (depthTexture_) {
        SDL_ReleaseGPUTexture(device_, depthTexture_);
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = static_cast<SDL_GPUTextureFormat>(depthFormat_);
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    depthTexture_ = SDL_CreateGPUTexture(device_, &info);
    if (!depthTexture_) {
        fail("SDL_CreateGPUTexture(depth)");
    }
    depthWidth_ = width;
    depthHeight_ = height;
}

MeshHandle Renderer::createMesh(const MeshData& data) {
    const auto vertexBytes = static_cast<Uint32>(data.vertices.size() * sizeof(Vertex));
    const auto indexBytes = static_cast<Uint32>(data.indices.size() * sizeof(std::uint16_t));

    GpuMesh mesh;
    mesh.indexCount = static_cast<std::uint32_t>(data.indices.size());

    SDL_GPUBufferCreateInfo bufferInfo{};
    bufferInfo.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bufferInfo.size = vertexBytes;
    mesh.vertexBuffer = SDL_CreateGPUBuffer(device_, &bufferInfo);
    bufferInfo.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    bufferInfo.size = indexBytes;
    mesh.indexBuffer = SDL_CreateGPUBuffer(device_, &bufferInfo);
    if (!mesh.vertexBuffer || !mesh.indexBuffer) {
        fail("SDL_CreateGPUBuffer");
    }

    // Envia vértices e índices num único buffer de transferência.
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = vertexBytes + indexBytes;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &transferInfo);
    if (!transfer) {
        fail("SDL_CreateGPUTransferBuffer");
    }
    auto* mapped = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(device_, transfer, false));
    std::memcpy(mapped, data.vertices.data(), vertexBytes);
    std::memcpy(mapped + vertexBytes, data.indices.data(), indexBytes);
    SDL_UnmapGPUTransferBuffer(device_, transfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTransferBufferLocation source{transfer, 0};
    SDL_GPUBufferRegion destination{mesh.vertexBuffer, 0, vertexBytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);

    source.offset = vertexBytes;
    destination = {mesh.indexBuffer, 0, indexBytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);

    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_, transfer);

    meshes_.push_back(mesh);
    return MeshHandle{static_cast<std::uint32_t>(meshes_.size() - 1)};
}

bool Renderer::beginFrame(const CameraData& camera, const Environment& env) {
    cmd_ = SDL_AcquireGPUCommandBuffer(device_);
    if (!cmd_) {
        fail("SDL_AcquireGPUCommandBuffer");
    }

    SDL_GPUTexture* swapchain = nullptr;
    Uint32 width = 0;
    Uint32 height = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd_, window_.handle(), &swapchain, &width,
                                               &height)) {
        fail("SDL_WaitAndAcquireGPUSwapchainTexture");
    }
    if (!swapchain) {
        // Janela minimizada ou swapchain indisponível: pula o frame.
        SDL_SubmitGPUCommandBuffer(cmd_);
        cmd_ = nullptr;
        return false;
    }
    ensureDepthTarget(width, height);

    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const glm::mat4 projection =
        glm::perspective(camera.fovYRadians, aspect, camera.nearZ, camera.farZ);
    viewProj_ = projection * camera.view;

    SDL_GPUColorTargetInfo color{};
    color.texture = swapchain;
    color.clear_color = {toDisplay(env.fogColor.r, env.exposure),
                         toDisplay(env.fogColor.g, env.exposure),
                         toDisplay(env.fogColor.b, env.exposure), 1.0f};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depthTexture_;
    depth.clear_depth = 1.0f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = true;

    pass_ = SDL_BeginGPURenderPass(cmd_, &color, 1, &depth);
    SDL_BindGPUGraphicsPipeline(pass_, pipeline_);

    const FrameUniforms frame{
        glm::vec4(glm::normalize(env.sunDirection), 0.0f),
        glm::vec4(env.sunColor, 0.0f),
        glm::vec4(env.skyAmbient, 0.0f),
        glm::vec4(env.groundAmbient, 0.0f),
        glm::vec4(env.fogColor, 0.0f),
        glm::vec4(camera.position, 1.0f),
        glm::vec4(env.fogDensity, env.fogStart, env.exposure, 0.0f),
    };
    SDL_PushGPUFragmentUniformData(cmd_, 0, &frame, sizeof(frame));
    return true;
}

void Renderer::draw(MeshHandle handle, const glm::mat4& model, const glm::vec4& color) {
    if (!pass_ || !handle.valid() || handle.id >= meshes_.size()) {
        return;
    }
    const GpuMesh& mesh = meshes_[handle.id];

    const DrawUniforms uniforms{viewProj_, model, glm::inverseTranspose(model), color};
    SDL_PushGPUVertexUniformData(cmd_, 0, &uniforms, sizeof(uniforms));

    const SDL_GPUBufferBinding vertexBinding{mesh.vertexBuffer, 0};
    const SDL_GPUBufferBinding indexBinding{mesh.indexBuffer, 0};
    SDL_BindGPUVertexBuffers(pass_, 0, &vertexBinding, 1);
    SDL_BindGPUIndexBuffer(pass_, &indexBinding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    SDL_DrawGPUIndexedPrimitives(pass_, mesh.indexCount, 1, 0, 0, 0);
}

void Renderer::endFrame() {
    if (pass_) {
        SDL_EndGPURenderPass(pass_);
        pass_ = nullptr;
    }
    if (cmd_) {
        SDL_SubmitGPUCommandBuffer(cmd_);
        cmd_ = nullptr;
    }
}

} // namespace cloth
