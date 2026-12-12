#pragma once

#include "Editor.h"
#include "GiBaker.h"
#include "ImGuiSystem.h"
#include "panels/Panels.h"

#include <izi/app/Layer.h>
#include <izi/render/SceneRenderer.h>
#include <izi/render/ShaderReloader.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace izi::editor {

class EditorLayer final : public Layer {
public:
    explicit EditorLayer(std::filesystem::path startPath = {}, bool gameplayAutotest = false);
    ~EditorLayer() override;

    void onAttach() override;
    void onDetach() override;
    bool onEvent(const SDL_Event& event) override;
    bool onQuitRequested() override;

    void onUpdate(float dt) override;
    void onFixedUpdate(float dt) override;
    void onLateUpdate(float dt, float alpha) override;
    void onRender(FrameContext& frame) override;

private:
    void drawInterface();
    void drawMenuBar();
    void drawToolbar();
    void drawStatusBar();
    void reloadShaders();
    void drawDockspace();
    void buildDefaultLayout(unsigned int dockspaceId);
    void drawModals();
    void drawToasts();
    void drawExportModal();
    void handleShortcuts();

    std::unique_ptr<Editor> editor_;
    std::unique_ptr<ImGuiSystem> imgui_;
    std::unique_ptr<SceneRenderer> sceneRenderer_;
    std::unique_ptr<ShaderReloader> shaders_;
    std::unique_ptr<ViewportPanel> viewport_;
    HierarchyPanel hierarchy_;
    InspectorPanel inspector_;
    EnvironmentPanel environment_;
    ConsolePanel console_;
    AssetsPanel assets_;
    CodePanel code_;
    ControlsPanel controls_;
    AnimationPanel animation_;
    ProfilerPanel profiler_;
    GameplayWindows gameplay_;
    GiBaker giBaker_;
    bool autotestRequested_ = false;
    std::unique_ptr<class GameplayAutotest> autotest_;

    bool showHierarchy_ = true;
    bool showInspector_ = true;
    bool showEnvironment_ = true;
    bool showConsole_ = true;
    bool showAssets_ = true;
    bool showCode_ = false;
    bool showControls_ = false;
    bool showAnimation_ = false;
    bool showProfiler_ = false;
    std::filesystem::path startPath_;
    bool resetLayout_ = false;
    bool openShortcuts_ = false;
    bool openPreferences_ = false;
    bool openExport_ = false;
    bool openAbout_ = false;
    bool showImGuiDemo_ = false;
};

} // namespace izi::editor
