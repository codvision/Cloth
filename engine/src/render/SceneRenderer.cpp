#include "izi/render/SceneRenderer.h"

#include "izi/render/RenderDevice.h"
#include "izi/render/RenderTarget.h"
#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace izi {

namespace {

// Precisam bater com o layout std140 de engine/shaders/lit.*
struct DrawUniforms {
    glm::mat4 viewProjection;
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

// Mesmo tonemap (ACES aproximado) + gama do shader, para o fundo combinar com a névoa.
float toDisplay(float linear, float exposure) {
    const float x = linear * exposure;
    const float mapped =
        std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
    return std::pow(mapped, 1.0f / 2.2f);
}

} // namespace

SceneRenderer::SceneRenderer(RenderDevice& device) : device_(device) {
    // Convenção do SDL GPU (SPIR-V): uniforms de vértice no set 1, de fragmento no set 3.
    SDL_GPUShader* vs = device_.loadShader("lit.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 1);
    SDL_GPUShader* fs = device_.loadShader("lit.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);

    SDL_GPUColorTargetDescription colorTarget{};
    colorTarget.format = device_.colorFormat();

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
    info.target_info.depth_stencil_format = device_.depthFormat();
    info.target_info.has_depth_stencil_target = true;

    litPipeline_ = SDL_CreateGPUGraphicsPipeline(device_.handle(), &info);
    SDL_ReleaseGPUShader(device_.handle(), vs);
    SDL_ReleaseGPUShader(device_.handle(), fs);
    if (!litPipeline_) {
        throw std::runtime_error(std::string("Falha ao criar o pipeline: ") + SDL_GetError());
    }
}

SceneRenderer::~SceneRenderer() {
    if (litPipeline_) {
        SDL_ReleaseGPUGraphicsPipeline(device_.handle(), litPipeline_);
    }
}

void SceneRenderer::render(SDL_GPUCommandBuffer* commandBuffer, RenderTarget& target,
                           const Scene& scene, const CameraData& camera) {
    stats_ = {};
    if (!target.color() || !target.depth()) {
        return;
    }

    const Environment& env = scene.environment();
    const glm::mat4 viewProjection = camera.projection(target.aspect()) * camera.view;

    SDL_GPUColorTargetInfo color{};
    color.texture = target.color();
    color.clear_color = {toDisplay(env.fogColor.r, env.exposure),
                         toDisplay(env.fogColor.g, env.exposure),
                         toDisplay(env.fogColor.b, env.exposure), 1.0f};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = target.depth();
    depth.clear_depth = 1.0f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = true;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commandBuffer, &color, 1, &depth);
    SDL_BindGPUGraphicsPipeline(pass, litPipeline_);

    const FrameUniforms frame{
        glm::vec4(env.sunDirection(), 0.0f),
        glm::vec4(env.sunColor * env.sunIntensity, 0.0f),
        glm::vec4(env.skyColor * env.skyIntensity, 0.0f),
        glm::vec4(env.groundColor * env.groundIntensity, 0.0f),
        glm::vec4(env.fogColor, 0.0f),
        glm::vec4(camera.position, 1.0f),
        glm::vec4(env.fogDensity, env.fogStart, env.exposure, 0.0f),
    };
    SDL_PushGPUFragmentUniformData(commandBuffer, 0, &frame, sizeof(frame));

    const MeshLibrary& meshes = device_.meshes();
    const GpuMesh* fallback = meshes.find("cube");
    const auto& registry = scene.registry();
    for (auto [e, renderer] : registry.view<const MeshRendererComponent>().each()) {
        const GpuMesh* mesh = meshes.find(renderer.mesh);
        if (!mesh) {
            mesh = fallback;
        }
        if (!mesh || renderer.color.a <= 0.0f) {
            continue;
        }

        const glm::mat4 model = scene.worldMatrix(e);
        const DrawUniforms uniforms{viewProjection, model, glm::inverseTranspose(model),
                                    renderer.color};
        SDL_PushGPUVertexUniformData(commandBuffer, 0, &uniforms, sizeof(uniforms));

        const SDL_GPUBufferBinding vertexBinding{mesh->vertexBuffer, 0};
        const SDL_GPUBufferBinding indexBinding{mesh->indexBuffer, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vertexBinding, 1);
        SDL_BindGPUIndexBuffer(pass, &indexBinding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
        SDL_DrawGPUIndexedPrimitives(pass, mesh->indexCount, 1, 0, 0, 0);
        ++stats_.drawCalls;
    }

    SDL_EndGPURenderPass(pass);
}

} // namespace izi
