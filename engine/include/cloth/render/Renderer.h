#pragma once

#include "cloth/render/Camera.h"
#include "cloth/render/Mesh.h"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <vector>

struct SDL_GPUDevice;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUTexture;
struct SDL_GPUBuffer;
struct SDL_GPUCommandBuffer;
struct SDL_GPURenderPass;

namespace cloth {

class Window;

// Iluminação e atmosfera da cena. Valores em espaço linear (HDR).
struct Environment {
    glm::vec3 sunDirection{-0.45f, -0.8f, -0.4f}; // direção para onde a luz viaja
    glm::vec3 sunColor{2.1f, 1.9f, 1.6f};
    glm::vec3 skyAmbient{0.16f, 0.19f, 0.24f};
    glm::vec3 groundAmbient{0.05f, 0.045f, 0.04f};
    glm::vec3 fogColor{0.30f, 0.34f, 0.40f};
    float fogDensity = 0.03f; // névoa por distância: separa visualmente as camadas
    float fogStart = 10.0f;   // a névoa só começa depois dessa distância da câmera
    float exposure = 1.0f;
};

// Renderer de forward shading sobre a API de GPU do SDL3 (Vulkan no Linux).
// Uso por frame:  if (beginFrame(cam, env)) { draw(...); ...; endFrame(); }
class Renderer {
public:
    explicit Renderer(Window& window);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    MeshHandle createMesh(const MeshData& data);

    bool beginFrame(const CameraData& camera, const Environment& environment);
    void draw(MeshHandle mesh, const glm::mat4& model, const glm::vec4& color);
    void endFrame();

private:
    struct GpuMesh {
        SDL_GPUBuffer* vertexBuffer = nullptr;
        SDL_GPUBuffer* indexBuffer = nullptr;
        std::uint32_t indexCount = 0;
    };

    void createPipeline();
    void ensureDepthTarget(std::uint32_t width, std::uint32_t height);

    Window& window_;
    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    SDL_GPUTexture* depthTexture_ = nullptr;
    std::uint32_t depthFormat_ = 0; // SDL_GPUTextureFormat
    std::uint32_t depthWidth_ = 0;
    std::uint32_t depthHeight_ = 0;

    std::vector<GpuMesh> meshes_;

    // Estado do frame atual
    SDL_GPUCommandBuffer* cmd_ = nullptr;
    SDL_GPURenderPass* pass_ = nullptr;
    glm::mat4 viewProj_{1.0f};
};

} // namespace cloth
