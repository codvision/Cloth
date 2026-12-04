#pragma once

#include "izi/scene/CameraData.h"

#include <cstdint>

struct SDL_GPUCommandBuffer;
struct SDL_GPUGraphicsPipeline;

namespace izi {

class RenderDevice;
class RenderTarget;
class Scene;

struct RenderStats {
    std::uint32_t drawCalls = 0;
};

// Desenha uma cena num RenderTarget (forward shading, luz do sol + ambiente + névoa).
class SceneRenderer {
public:
    explicit SceneRenderer(RenderDevice& device);
    ~SceneRenderer();

    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    void render(SDL_GPUCommandBuffer* commandBuffer, RenderTarget& target, const Scene& scene,
                const CameraData& camera);

    const RenderStats& stats() const { return stats_; }

private:
    RenderDevice& device_;
    SDL_GPUGraphicsPipeline* litPipeline_ = nullptr;
    RenderStats stats_;
};

} // namespace izi
