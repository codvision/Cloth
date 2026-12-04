#pragma once

#include <string>

union SDL_Event;
struct ImFont;

namespace izi {
class Window;
class RenderDevice;
struct FrameContext;
} // namespace izi

namespace izi::editor {

// Integração do Dear ImGui com SDL3 + SDL GPU: fontes, tema, escala de DPI e desenho.
class ImGuiSystem {
public:
    ImGuiSystem(Window& window, RenderDevice& device);
    ~ImGuiSystem();

    ImGuiSystem(const ImGuiSystem&) = delete;
    ImGuiSystem& operator=(const ImGuiSystem&) = delete;

    void processEvent(const SDL_Event& event);
    void beginFrame();
    void render(const FrameContext& frame); // desenha a interface no swapchain

    ImFont* monospaceFont() const { return monoFont_; }

private:
    std::string iniPath_;
    ImFont* monoFont_ = nullptr;
};

} // namespace izi::editor
