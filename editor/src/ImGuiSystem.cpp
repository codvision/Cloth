#include "ImGuiSystem.h"

#include "Theme.h"

#include <izi/app/Layer.h>
#include <izi/core/Log.h>
#include <izi/platform/Window.h>
#include <izi/render/RenderDevice.h>

#include <ImGuizmo.h>
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

#include <filesystem>

namespace izi::editor {

ImGuiSystem::ImGuiSystem(Window& window, RenderDevice& device) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    // O layout das janelas fica na pasta de preferências do usuário.
    if (char* prefPath = SDL_GetPrefPath("IziEngine", "Editor")) {
        iniPath_ = std::string(prefPath) + "layout.ini";
        SDL_free(prefPath);
        io.IniFilename = iniPath_.c_str();
    }

    const float scale = window.contentScale();
    ImGuiStyle& style = ImGui::GetStyle();
    theme::apply(style);
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;

    const char* base = SDL_GetBasePath();
    const std::filesystem::path fonts = std::filesystem::path(base ? base : "") / "resources" / "fonts";
    const auto uiFont = fonts / "Roboto-Medium.ttf";
    const auto monoFont = fonts / "Cousine-Regular.ttf";
    if (std::filesystem::exists(uiFont)) {
        io.Fonts->AddFontFromFileTTF(uiFont.string().c_str(), 16.0f);
    } else {
        log::warn("Fonte da interface não encontrada em {}; usando a padrão", uiFont.string());
        io.Fonts->AddFontDefault();
    }
    if (std::filesystem::exists(monoFont)) {
        monoFont_ = io.Fonts->AddFontFromFileTTF(monoFont.string().c_str(), 15.0f);
    }

    ImGui_ImplSDL3_InitForSDLGPU(window.handle());
    ImGui_ImplSDLGPU3_InitInfo info{};
    info.Device = device.handle();
    info.ColorTargetFormat = device.colorFormat();
    info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    ImGui_ImplSDLGPU3_Init(&info);

    ImGuizmo::Style& gizmo = ImGuizmo::GetStyle();
    gizmo.TranslationLineThickness = 4.0f;
    gizmo.TranslationLineArrowSize = 8.0f;
    gizmo.RotationLineThickness = 3.0f;
    gizmo.ScaleLineThickness = 4.0f;
    gizmo.CenterCircleSize = 7.0f;
}

ImGuiSystem::~ImGuiSystem() {
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

void ImGuiSystem::processEvent(const SDL_Event& event) {
    ImGui_ImplSDL3_ProcessEvent(&event);
}

void ImGuiSystem::beginFrame() {
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    ImGuizmo::BeginFrame();
}

void ImGuiSystem::render(const FrameContext& frame) {
    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    ImGui_ImplSDLGPU3_PrepareDrawData(drawData, frame.commandBuffer);

    SDL_GPUColorTargetInfo target{};
    target.texture = frame.swapchain;
    target.clear_color = {0.078f, 0.086f, 0.102f, 1.0f};
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(frame.commandBuffer, &target, 1, nullptr);
    ImGui_ImplSDLGPU3_RenderDrawData(drawData, frame.commandBuffer, pass);
    SDL_EndGPURenderPass(pass);
}

} // namespace izi::editor
