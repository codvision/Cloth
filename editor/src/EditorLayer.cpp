#include "EditorLayer.h"

#include "GameplayAutotest.h"

#include "Theme.h"
#include "Widgets.h"

#include <izi/app/Application.h>
#include <izi/audio/AudioDevice.h>
#include <izi/core/Log.h>
#include <izi/core/Profiler.h>
#include <izi/core/Text.h>
#include <izi/render/RenderDevice.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <format>

namespace izi::editor {

namespace {
constexpr const char* kUnsavedPopup = "Alterações não salvas";
constexpr const char* kPathPopup = "Caminho do arquivo";
constexpr const char* kShortcutsPopup = "Atalhos do teclado";
constexpr const char* kPreferencesPopup = "Preferências";
constexpr const char* kExportPopup = "Exportar jogo";

// "fase1.izscene — meu_jogo/cenas" para o menu de recentes.
std::string recentLabel(const std::filesystem::path& path) {
    const std::filesystem::path parent = path.parent_path();
    return path.filename().string() + "  —  " + parent.parent_path().filename().string() + "/" +
           parent.filename().string();
}
constexpr const char* kAboutPopup = "Sobre a IziEngine";
} // namespace

EditorLayer::EditorLayer(std::filesystem::path startPath, bool gameplayAutotest)
    : Layer("Editor"), autotestRequested_(gameplayAutotest), startPath_(std::move(startPath)) {}
EditorLayer::~EditorLayer() = default;

void EditorLayer::onAttach() {
    RenderDevice& device = app().renderDevice();
    editor_ = std::make_unique<Editor>(app());
    imgui_ = std::make_unique<ImGuiSystem>(app().window(), device);
    sceneRenderer_ = std::make_unique<SceneRenderer>(device);
    shaders_ = std::make_unique<ShaderReloader>();
    viewport_ = std::make_unique<ViewportPanel>(device, *sceneRenderer_);
    if (!startPath_.empty()) {
        if (std::filesystem::is_directory(startPath_)) {
            editor_->setProjectRoot(startPath_);
        } else {
            editor_->openScenePath(startPath_);
        }
    } else {
        // Sem argumento: a última cena; na primeira vez, a demo que vem com a engine
        // (pacote do Windows/Linux: exemplos/ ao lado do executável).
        const EditorSettings& settings = editor_->settings();
        std::error_code ec;
        const char* base = SDL_GetBasePath();
        const std::filesystem::path demo =
            std::filesystem::path(reinterpret_cast<const char8_t*>(base ? base : "")) / "exemplos" /
            "demo" / "cenas" / "demo.izscene";
        if (settings.reopenLastScene && !settings.recentScenes.empty() &&
            std::filesystem::exists(settings.recentScenes.front(), ec)) {
            editor_->openScenePath(settings.recentScenes.front());
        } else if (settings.recentScenes.empty() && std::filesystem::exists(demo, ec)) {
            editor_->openScenePath(demo);
        }
    }
    log::info("Editor pronto. Pressione F5 para jogar a cena.");
}

void EditorLayer::onDetach() {
    viewport_.reset();
    shaders_.reset();
    sceneRenderer_.reset();
    imgui_.reset();
    editor_.reset();
}

bool EditorLayer::onEvent(const SDL_Event& event) {
    imgui_->processEvent(event);
    if (event.type == SDL_EVENT_DROP_FILE && event.drop.data) {
        // Arquivo arrastado do Explorer: o painel sob o ponto (Assets ou cena) decide.
        editor_->queueDrop({text::toPath(event.drop.data), event.drop.x, event.drop.y});
    }
    return false;
}

bool EditorLayer::onQuitRequested() {
    editor_->requestQuit(); // pergunta se há alterações não salvas
    return false;           // o Editor chama app().quit() quando puder fechar
}

// ---------------------------------------------------------------------------
// Simulação: só roda no modo de jogo
// ---------------------------------------------------------------------------
void EditorLayer::reloadShaders() {
    std::string error;
    if (sceneRenderer_->reloadPipelines(&error)) {
        log::info("Pipelines recriados com os shaders novos");
    } else {
        log::error("Shaders novos não foram aceitos pela GPU: {}", error);
    }
}

void EditorLayer::onUpdate(float dt) {
    if (shaders_->poll()) {
        reloadShaders();
    }
    {
        IZI_PROFILE("Áudio");
        editor_->updateAudio(dt);
    }
    app().input().setMap(editor_->inputMap()); // controles do projeto (Janela > Controles do jogo)
    if (editor_->mode() != Mode::Play) {
        return;
    }
    // O personagem só recebe o teclado com a cena em foco (não ao digitar num campo).
    PlayerInput input;
    if (viewport_->isFocused() && !ImGui::GetIO().WantTextInput) {
        input = app().input().playerInput();
    }
    editor_->scene().update(dt, input);
}

void EditorLayer::onFixedUpdate(float dt) {
    if (editor_->mode() == Mode::Play || (editor_->mode() == Mode::Paused && editor_->consumeStep())) {
        editor_->scene().fixedUpdate(dt);
    }
}

void EditorLayer::onLateUpdate(float dt, float alpha) {
    if (editor_->mode() != Mode::Edit) {
        editor_->scene().lateUpdate(dt, editor_->mode() == Mode::Paused ? 1.0f : alpha);
    }
}

// ---------------------------------------------------------------------------
// Quadro
// ---------------------------------------------------------------------------
void EditorLayer::onRender(FrameContext& frame) {
    viewport_->prepare();
    {
        IZI_PROFILE("Interface do editor");
        imgui_->beginFrame();
        editor_->beginFrame();
        handleShortcuts();
        drawInterface();
    }
    giBaker_.update(*editor_, *sceneRenderer_); // luz indireta: algumas sondas por quadro
    {
        IZI_PROFILE("Cena");
        viewport_->render(frame.commandBuffer, *editor_); // cena -> textura do viewport
    }
    IZI_PROFILE("Interface (GPU)");
    imgui_->render(frame); // interface -> janela
}

void EditorLayer::drawInterface() {
    drawMenuBar();
    drawToolbar();
    drawStatusBar();
    drawDockspace();

    viewport_->draw(*editor_);
    if (showHierarchy_) hierarchy_.draw(*editor_, &showHierarchy_);
    if (showInspector_) inspector_.draw(*editor_, &showInspector_);
    if (showEnvironment_) environment_.draw(*editor_, *sceneRenderer_, &showEnvironment_);
    if (showConsole_) console_.draw(*editor_, &showConsole_, imgui_->monospaceFont());
    if (showAssets_) assets_.draw(*editor_, &showAssets_);
    code_.draw(*editor_, &showCode_, imgui_->monospaceFont()); // abre sozinho ao pedir um script
    if (editor_->consumeAnimationWindowRequest()) {
        showAnimation_ = true;
        ImGui::SetWindowFocus(window::kAnimation);
    }
    if (showProfiler_) {
        profiler_.draw(*editor_, *sceneRenderer_, &showProfiler_);
    }
    if (showAnimation_) {
        animation_.draw(*editor_, &showAnimation_);
    }
    if (showControls_) {
        controls_.draw(*editor_, app().input(), &showControls_);
    }
    if (gameplay_.consumeControlsRequest()) {
        showControls_ = true;
        ImGui::SetWindowFocus(window::kControls);
    }
    gameplay_.draw(*editor_, app().input()); // as seis janelas de gameplay
    if (showImGuiDemo_) ImGui::ShowDemoWindow(&showImGuiDemo_);
    editor_->processDrops(); // o que nenhum painel pegou vai para a pasta padrão do tipo

    drawModals();
    drawToasts();
    if (autotestRequested_ && !autotest_) {
        autotest_ = std::make_unique<GameplayAutotest>(*editor_, gameplay_, app());
    }
    if (autotest_) {
        autotest_->update();
    }
}

void EditorLayer::handleShortcuts() {
    Editor& ed = *editor_;
    constexpr ImGuiInputFlags global = ImGuiInputFlags_RouteGlobal;

    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, global)) ed.newScene(false);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, global)) ed.openScene();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, global)) ed.saveScene();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, global)) ed.saveSceneAs();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_E, global) && ed.isEditing()) openExport_ = true;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, global)) ed.undo();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, global) ||
        ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, global)) {
        ed.redo();
    }
    if (ImGui::Shortcut(ImGuiKey_F5, global)) {
        if (ed.mode() == Mode::Edit) {
            ed.play();
            viewport_->requestWindowFocus();
        } else {
            ed.stop();
        }
    }
    if (ImGui::Shortcut(ImGuiKey_F6, global)) ed.togglePause();
    if (ImGui::Shortcut(ImGuiKey_F7, global)) ed.stepFrame();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_R, global) && shaders_->available()) {
        shaders_->requestAll();
    }

    if (ed.mode() == Mode::Edit && !ImGui::GetIO().WantTextInput) {
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D, global)) ed.duplicateSelected();
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C, global)) ed.copySelected();
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_X, global)) ed.cutSelected();
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_V, global)) ed.paste();
        if (ImGui::Shortcut(ImGuiKey_Delete, global)) ed.deleteSelected();
        if (ImGui::Shortcut(ImGuiKey_Escape, global)) ed.clearSelection();
    }
}

// ---------------------------------------------------------------------------
// Menu, barra de ferramentas e barra de status
// ---------------------------------------------------------------------------
void EditorLayer::drawMenuBar() {
    Editor& ed = *editor_;
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    // "Logotipo"
    ImGui::TextColored(theme::kAccent, "izi");
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::TextUnformatted("engine");
    ImGui::Dummy({ui::em(0.6f), 0.0f});

    if (ImGui::BeginMenu("Arquivo")) {
        if (ImGui::MenuItem("Nova cena", "Ctrl+N")) ed.newScene(false);
        if (ImGui::MenuItem("Nova cena de demonstração")) ed.newScene(true);
        ImGui::Separator();
        if (ImGui::MenuItem("Abrir...", "Ctrl+O")) ed.openScene();
        EditorSettings& settings = ed.settings();
        if (ImGui::BeginMenu("Abrir recente",
                             !settings.recentScenes.empty() || !settings.recentProjects.empty())) {
            std::optional<std::filesystem::path> scene;
            std::optional<std::filesystem::path> project;
            if (!settings.recentScenes.empty()) {
                ImGui::SeparatorText("Cenas");
                for (const auto& path : settings.recentScenes) {
                    if (ImGui::MenuItem(recentLabel(path).c_str())) scene = path;
                    ImGui::SetItemTooltip("%s", path.string().c_str());
                }
            }
            if (!settings.recentProjects.empty()) {
                ImGui::SeparatorText("Projetos");
                for (const auto& path : settings.recentProjects) {
                    if (ImGui::MenuItem(path.filename().string().c_str())) project = path;
                    ImGui::SetItemTooltip("%s", path.string().c_str());
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Limpar lista")) {
                settings.recentScenes.clear();
                settings.recentProjects.clear();
                ed.saveSettings();
            }
            ImGui::EndMenu();
            // Depois do menu: abrir pode mexer na lista que estava sendo percorrida.
            std::error_code ec;
            if (scene) {
                if (std::filesystem::exists(*scene, ec)) {
                    ed.openScenePath(*scene);
                } else {
                    ed.notify("Arquivo não existe mais: " + scene->string(), true);
                    std::erase(settings.recentScenes, *scene);
                    ed.saveSettings();
                }
            }
            if (project) {
                if (std::filesystem::is_directory(*project, ec)) {
                    ed.setProjectRoot(*project);
                } else {
                    ed.notify("Pasta não existe mais: " + project->string(), true);
                    std::erase(settings.recentProjects, *project);
                    ed.saveSettings();
                }
            }
        }
        if (ImGui::MenuItem("Salvar", "Ctrl+S", false, ed.isEditing())) ed.saveScene();
        if (ImGui::MenuItem("Salvar como...", "Ctrl+Shift+S", false, ed.isEditing())) ed.saveSceneAs();
        ImGui::Separator();
        if (ImGui::MenuItem("Novo projeto...")) ed.chooseNewProjectFolder();
        if (ImGui::MenuItem("Abrir pasta do projeto...")) ed.chooseProjectFolder();
        if (ImGui::MenuItem("Importar modelo ou som...", nullptr, false, ed.isEditing())) ed.importModel();
        ImGui::Separator();
        if (ImGui::MenuItem("Exportar jogo...", "Ctrl+Shift+E", false, ed.isEditing())) openExport_ = true;
        ImGui::Separator();
        if (ImGui::MenuItem("Sair")) ed.requestQuit();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Editar")) {
        const std::string undo = ed.canUndo() ? "Desfazer: " + ed.undoLabel() : "Desfazer";
        const std::string redo = ed.canRedo() ? "Refazer: " + ed.redoLabel() : "Refazer";
        if (ImGui::MenuItem(undo.c_str(), "Ctrl+Z", false, ed.canUndo())) ed.undo();
        if (ImGui::MenuItem(redo.c_str(), "Ctrl+Y", false, ed.canRedo())) ed.redo();
        ImGui::Separator();
        const bool hasSelection = static_cast<bool>(ed.selected());
        const bool editing = ed.isEditing();
        if (ImGui::MenuItem("Recortar", "Ctrl+X", false, hasSelection && editing)) ed.cutSelected();
        if (ImGui::MenuItem("Copiar", "Ctrl+C", false, hasSelection)) ed.copySelected();
        if (ImGui::MenuItem("Colar", "Ctrl+V", false, editing)) ed.paste();
        ImGui::Separator();
        if (ImGui::MenuItem("Duplicar", "Ctrl+D", false, hasSelection && editing)) ed.duplicateSelected();
        if (ImGui::MenuItem("Excluir", "Del", false, hasSelection && editing)) ed.deleteSelected();
        if (ImGui::MenuItem("Salvar como prefab", nullptr, false, hasSelection)) ed.savePrefab(ed.selected());
        if (ImGui::MenuItem("Focar na seleção", "F", false, hasSelection)) ed.requestFocusOnSelection();
        ImGui::Separator();
        if (ImGui::MenuItem("Preferências...")) openPreferences_ = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Entidade")) {
        for (EntityPreset preset : kAllPresets) {
            if (ImGui::MenuItem(presetLabel(preset))) ed.createEntity(preset);
        }
        ImGui::Separator();
        if (ImGui::BeginMenu("Gameplay")) {
            gameplayCreateMenu(ed);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Executar")) {
        if (ImGui::MenuItem(ed.isEditing() ? "Jogar" : "Parar", "F5")) {
            if (ed.isEditing()) {
                ed.play();
                viewport_->requestWindowFocus();
            } else {
                ed.stop();
            }
        }
        if (ImGui::MenuItem(ed.mode() == Mode::Paused ? "Continuar" : "Pausar", "F6", false, !ed.isEditing())) {
            ed.togglePause();
        }
        if (ImGui::MenuItem("Avançar um passo", "F7")) ed.stepFrame();
        ImGui::Separator();
        if (ImGui::MenuItem("Recompilar shaders", "Ctrl+Shift+R", false, shaders_->available() && !shaders_->busy())) {
            shaders_->requestAll();
        }
        if (!shaders_->available()) {
            ImGui::SetItemTooltip("Indisponível: %s.", shaders_->unavailableReason().c_str());
        } else {
            ImGui::SetItemTooltip("Os shaders já recarregam sozinhos ao salvar um arquivo em\n%s.\n"
                                  "Isto recompila todos de uma vez.",
                                  shaders_->sourceDir().string().c_str());
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Janela")) {
        ImGui::MenuItem(window::kHierarchy, nullptr, &showHierarchy_);
        ImGui::MenuItem(window::kInspector, nullptr, &showInspector_);
        ImGui::MenuItem(window::kEnvironment, nullptr, &showEnvironment_);
        ImGui::MenuItem(window::kConsole, nullptr, &showConsole_);
        ImGui::MenuItem(window::kAssets, nullptr, &showAssets_);
        ImGui::MenuItem(window::kCode, nullptr, &showCode_);
        ImGui::MenuItem(window::kControls, nullptr, &showControls_);
        ImGui::MenuItem(window::kAnimation, nullptr, &showAnimation_);
        ImGui::MenuItem(window::kProfiler, nullptr, &showProfiler_);
        if (ImGui::BeginMenu("Gameplay")) {
            gameplay_.windowMenuItems();
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Restaurar layout padrão")) {
            showHierarchy_ = showInspector_ = showEnvironment_ = showConsole_ = showAssets_ = true;
            resetLayout_ = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Ajuda")) {
        if (ImGui::MenuItem("Atalhos do teclado")) openShortcuts_ = true;
        if (ImGui::MenuItem("Demonstração de widgets (ImGui)", nullptr, &showImGuiDemo_)) {}
        ImGui::Separator();
        if (ImGui::MenuItem("Sobre a IziEngine")) openAbout_ = true;
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

void EditorLayer::drawToolbar() {
    Editor& ed = *editor_;
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float height = ImGui::GetFrameHeight() + ui::em(0.8f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ui::em(0.6f), ui::em(0.4f)});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    if (ImGui::BeginViewportSideBar("##barra", viewport, ImGuiDir_Up, height, flags)) {
        // Esquerda: criar + desfazer/refazer
        if (ImGui::Button("+ Criar")) {
            ImGui::OpenPopup("criar");
        }
        ImGui::SetItemTooltip("Adicionar uma entidade à cena");
        if (ImGui::BeginPopup("criar")) {
            for (EntityPreset preset : kAllPresets) {
                if (ImGui::MenuItem(presetLabel(preset))) ed.createEntity(preset);
            }
            ImGui::Separator();
            if (ImGui::BeginMenu("Gameplay")) {
                gameplayCreateMenu(ed);
                ImGui::EndMenu();
            }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!ed.canUndo());
        if (ImGui::ArrowButton("##desfazer", ImGuiDir_Left)) ed.undo();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", ed.canUndo() ? ("Desfazer: " + ed.undoLabel() + " (Ctrl+Z)").c_str() : "Nada para desfazer");
        ImGui::SameLine();
        ImGui::BeginDisabled(!ed.canRedo());
        if (ImGui::ArrowButton("##refazer", ImGuiDir_Right)) ed.redo();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", ed.canRedo() ? ("Refazer: " + ed.redoLabel() + " (Ctrl+Y)").c_str() : "Nada para refazer");

        // Centro: controles de execução
        const float button = ImGui::GetFrameHeight() * 1.25f;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float groupWidth = button * 3.0f + spacing * 2.0f;
        ImGui::SameLine((ImGui::GetWindowWidth() - groupWidth) * 0.5f);
        const bool editing = ed.isEditing();
        if (ui::iconButton("##jogar", editing ? ui::Icon::Play : ui::Icon::Stop, !editing,
                           editing ? "Jogar (F5)" : "Parar (F5)")) {
            if (editing) {
                ed.play();
                viewport_->requestWindowFocus();
            } else {
                ed.stop();
            }
        }
        ImGui::SameLine();
        if (ui::iconButton("##pausar", ui::Icon::Pause, ed.mode() == Mode::Paused, "Pausar (F6)", !editing)) {
            ed.togglePause();
        }
        ImGui::SameLine();
        if (ui::iconButton("##passo", ui::Icon::Step, false, "Avançar um passo (F7)")) {
            ed.stepFrame();
        }

        // Direita: som do editor
        ImGui::SameLine(ImGui::GetWindowWidth() - button - ImGui::GetStyle().WindowPadding.x - ui::em(0.4f));
        EditorSettings& settings = ed.settings();
        const std::string soundTip =
            settings.muted ? std::string("Som desligado — clique para ligar")
                           : std::format("Som ligado ({:.0f}%) — clique para desligar\n"
                                         "Volume em Editar → Preferências",
                                         settings.volume * 100.0f);
        if (ui::iconButton("##som", settings.muted ? ui::Icon::Muted : ui::Icon::Sound, false, soundTip.c_str())) {
            settings.muted = !settings.muted;
            ed.applyVolume();
            ed.saveSettings();
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void EditorLayer::drawStatusBar() {
    Editor& ed = *editor_;
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float height = ImGui::GetFrameHeight();
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ui::em(0.6f), ui::em(0.15f)});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    if (ImGui::BeginViewportSideBar("##status", viewport, ImGuiDir_Down, height, flags)) {
        // Modo
        const char* mode = "EDITANDO";
        ImVec4 modeColor = theme::kTextMuted;
        if (ed.mode() == Mode::Play) {
            mode = "EXECUTANDO";
            modeColor = theme::kAccent;
        } else if (ed.mode() == Mode::Paused) {
            mode = "PAUSADO";
            modeColor = theme::kWarning;
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(modeColor, "%s", mode);
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        ImGui::TextUnformatted(ed.displayName().c_str());
        if (ed.isDirty()) {
            ImGui::SameLine();
            ImGui::TextColored(theme::kWarning, "• não salvo");
        }
        // Shader com erro: o jogo segue com a versão anterior, mas avisa até ser corrigido.
        const auto& diagnostics = shaders_->diagnostics();
        const auto firstError = std::find_if(diagnostics.begin(), diagnostics.end(),
                                             [](const shaders::Diagnostic& d) { return d.error; });
        if (firstError != diagnostics.end()) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextColored(theme::kError, "Erro no shader %s:%d", firstError->file.c_str(), firstError->line);
            ImGui::SetItemTooltip("%s\n\nA versão anterior continua em uso. Detalhes no Console.",
                                  firstError->message.c_str());
        } else if (shaders_->busy()) {
            ImGui::SameLine();
            ImGui::TextDisabled("| compilando shaders...");
        }

        // Estatísticas à direita
        const RenderStats& render = sceneRenderer_->stats();
        const std::string lights = render.shadowedLights > 0
                                       ? std::format("{} luzes ({} com sombra)", render.pointLights, render.shadowedLights)
                                       : std::format("{} luzes", render.pointLights);
        const std::string stats = std::format(
            "{} entidades   {} draws   {}   {:.0f} FPS ({:.1f} ms)   {}",
            ed.scene().entityCount(), render.drawCalls, lights, ImGui::GetIO().Framerate,
            1000.0f / std::max(ImGui::GetIO().Framerate, 1.0f), app().renderDevice().backendName());
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(stats.c_str()).x - ui::em(0.8f));
        ImGui::TextDisabled("%s", stats.c_str());
        if (ImGui::IsItemClicked()) {
            showProfiler_ = true;
            ImGui::SetWindowFocus(window::kProfiler);
        }
        ImGui::SetItemTooltip("Clique para abrir o Profiler");
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// ---------------------------------------------------------------------------
// Docking
// ---------------------------------------------------------------------------
void EditorLayer::drawDockspace() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImGuiID dockspaceId = ImHashStr("IziDockspace");
    if (resetLayout_ || ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
        buildDefaultLayout(dockspaceId);
        resetLayout_ = false;
    }
    ImGui::DockSpaceOverViewport(dockspaceId, viewport);
}

void EditorLayer::buildDefaultLayout(unsigned int dockspaceId) {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);

    ImGuiID center = dockspaceId;
    const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.18f, nullptr, &center);
    ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.27f, nullptr, &center);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.24f, nullptr, &center);
    const ImGuiID rightBottom = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.42f, nullptr, &right);

    ImGui::DockBuilderDockWindow(window::kViewport, center);
    ImGui::DockBuilderDockWindow(window::kCode, center); // aba ao lado da cena
    ImGui::DockBuilderDockWindow(window::kHierarchy, left);
    ImGui::DockBuilderDockWindow(window::kInspector, right);
    ImGui::DockBuilderDockWindow(window::kEnvironment, rightBottom);
    ImGui::DockBuilderDockWindow(window::kConsole, bottom);
    ImGui::DockBuilderDockWindow(window::kAssets, bottom);
    // Janelas de gameplay (Janela > Gameplay): a lista de Actors junto da hierarquia, o
    // GameMode junto do ambiente e os editores ao lado do inspetor.
    for (const gameplay::WindowInfo& info : gameplay::windows()) {
        const ImGuiID node = info.id == gameplay::Window::ActorManager ? left
                             : info.id == gameplay::Window::GameMode   ? rightBottom
                                                                       : right;
        ImGui::DockBuilderDockWindow(info.title, node);
    }
    ImGui::DockBuilderFinish(dockspaceId);
}

// ---------------------------------------------------------------------------
// Janelas modais e avisos
// ---------------------------------------------------------------------------
void EditorLayer::drawModals() {
    Editor& ed = *editor_;
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    const ImGuiWindowFlags modalFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;

    // ---- Alterações não salvas
    if (ed.pendingAction() != Editor::PendingAction::None && !ImGui::IsPopupOpen(kUnsavedPopup)) {
        ImGui::OpenPopup(kUnsavedPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kUnsavedPopup, nullptr, modalFlags)) {
        const std::vector<std::string> scripts =
            ed.pendingAction() == Editor::PendingAction::Quit ? ed.unsavedCode() : std::vector<std::string>{};
        if (scripts.empty() || ed.isDirty()) {
            ImGui::Text("Salvar as alterações em \"%s\"?", ed.displayName().c_str());
        }
        if (!scripts.empty()) {
            ImGui::Text(scripts.size() == 1 ? "Script alterado:" : "Scripts alterados:");
            for (const std::string& name : scripts) {
                ImGui::BulletText("%s", name.c_str());
            }
        }
        ImGui::TextDisabled("Se não salvar, as alterações serão perdidas.");
        ImGui::Spacing();
        const float w = ui::em(7.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, theme::kAccentSoft);
        if (ImGui::Button("Salvar", {w, 0})) {
            ImGui::CloseCurrentPopup();
            ed.resolvePending(Editor::PendingChoice::Save);
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::Button("Não salvar", {w, 0})) {
            ImGui::CloseCurrentPopup();
            ed.resolvePending(Editor::PendingChoice::Discard);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar", {w, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
            ed.resolvePending(Editor::PendingChoice::Cancel);
        }
        ImGui::EndPopup();
    }

    // ---- Caminho de arquivo (quando o diálogo do sistema não está disponível)
    Editor::PathPrompt& prompt = ed.pathPrompt();
    if (prompt.open && !ImGui::IsPopupOpen(kPathPopup)) {
        ImGui::OpenPopup(kPathPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kPathPopup, nullptr, modalFlags)) {
        using Kind = Editor::DialogKind;
        const char* question = "Abrir a cena:";
        const char* action = "Abrir";
        switch (prompt.kind) {
        case Kind::OpenScene:   break;
        case Kind::SaveScene:   question = "Salvar a cena em:"; action = "Salvar"; break;
        case Kind::OpenProject: question = "Pasta do projeto:"; break;
        case Kind::NewProject:  question = "Criar projeto na pasta:"; action = "Criar"; break;
        case Kind::ImportModel: question = "Modelo ou som a importar (.glb, .gltf, .wav ou .ogg):"; action = "Importar"; break;
        case Kind::ImportFiles: question = "Arquivo a copiar para a pasta aberta no painel Assets:"; action = "Importar"; break;
        case Kind::ExportFolder: question = "Pasta de destino do jogo:"; break;
        }
        ImGui::TextUnformatted(question);
        ImGui::SetNextItemWidth(ui::em(32.0f));
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        const bool enter = ImGui::InputText("##caminho", &prompt.path, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Spacing();
        if (ImGui::Button(action, {ui::em(7.0f), 0}) || enter) {
            ImGui::CloseCurrentPopup();
            ed.submitPathPrompt();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar", {ui::em(7.0f), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
            prompt.open = false;
        }
        ImGui::EndPopup();
    }

    // ---- Preferências
    if (std::exchange(openPreferences_, false)) {
        ImGui::OpenPopup(kPreferencesPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kPreferencesPopup, nullptr, modalFlags)) {
        ToolSettings& tools = ed.tools();
        EditorSettings& settings = ed.settings();
        ImGui::SeparatorText("Ao abrir");
        ImGui::Checkbox("Reabrir a última cena", &settings.reopenLastScene);
        ImGui::SeparatorText("Viewport");
        ImGui::Checkbox("Mostrar a grade do chão", &tools.showGrid);
        ImGui::Checkbox("Mostrar todos os colisores", &tools.showColliders);
        ImGui::SeparatorText("Encaixe (Ctrl ou botão de encaixe)");
        ImGui::SetNextItemWidth(ui::em(8.0f));
        ImGui::DragFloat("Mover (m)", &tools.snapMove, 0.05f, 0.05f, 10.0f, "%.2f");
        ImGui::SetNextItemWidth(ui::em(8.0f));
        ImGui::DragFloat("Girar (graus)", &tools.snapRotate, 0.5f, 1.0f, 90.0f, "%.0f");
        ImGui::SetNextItemWidth(ui::em(8.0f));
        ImGui::DragFloat("Escalar", &tools.snapScale, 0.01f, 0.01f, 5.0f, "%.2f");
        ImGui::SeparatorText("Scripts");
        ImGui::Checkbox("Editar scripts na janela Código", &settings.internalCodeEditor);
        ImGui::SetItemTooltip("Desmarcado, os scripts abrem no programa padrão do sistema (VS Code, Bloco de Notas...)");
        ImGui::SeparatorText("Som");
        float percent = settings.volume * 100.0f;
        ImGui::SetNextItemWidth(ui::em(8.0f));
        if (ImGui::SliderFloat("Volume", &percent, 0.0f, 100.0f, "%.0f%%")) {
            settings.volume = percent / 100.0f;
            ed.applyVolume();
        }
        if (ImGui::Checkbox("Sem som", &settings.muted)) {
            ed.applyVolume();
        }
        if (!ed.app().audio().available()) {
            ImGui::TextColored(theme::kWarning, "Nenhuma saída de áudio encontrada neste computador.");
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Salvas em %s", EditorSettings::filePath().string().c_str());
        ImGui::Spacing();
        if (ImGui::Button("Fechar", {ui::em(7.0f), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ed.saveSettings();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // ---- Exportar jogo
    if (std::exchange(openExport_, false)) {
        ed.prepareExport();
        ImGui::OpenPopup(kExportPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kExportPopup, nullptr, modalFlags)) {
        drawExportModal();
        ImGui::EndPopup();
    }

    // ---- Atalhos
    if (std::exchange(openShortcuts_, false)) {
        ImGui::OpenPopup(kShortcutsPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kShortcutsPopup, nullptr, modalFlags)) {
        static constexpr std::pair<const char*, const char*> kShortcuts[] = {
            {"Ctrl+N / Ctrl+O", "Nova cena / abrir"},
            {"Ctrl+S / Ctrl+Shift+S", "Salvar / salvar como"},
            {"Ctrl+Shift+E", "Exportar o jogo"},
            {"Ctrl+Z / Ctrl+Y", "Desfazer / refazer"},
            {"Ctrl+D / Del", "Duplicar / excluir seleção"},
            {"Ctrl+X / Ctrl+C / Ctrl+V", "Recortar / copiar / colar entidades"},
            {"F5 / F6 / F7", "Jogar e parar / pausar / avançar um passo"},
            {"W A S D / setas", "Andar com a vista (mouse sobre a cena)"},
            {"Q / E", "Descer / subir a vista"},
            {"Shift (segurando)", "Andar mais rápido"},
            {"Direito + WASD", "Olhar em volta enquanto anda; a roda muda a velocidade"},
            {"1 2 3 4", "Selecionar / mover / girar / escalar (na cena)"},
            {"Ctrl (segurando)", "Encaixar na grade ao usar o gizmo"},
            {"F", "Focar na seleção (sem seleção: vista lateral)"},
            {"Botão direito", "Girar a vista (em volta do objeto selecionado)"},
            {"Botão do meio / Shift+direito", "Mover a vista"},
            {"Roda do mouse", "Aproximar / afastar"},
            {"WASD, Espaço", "Andar e pular (jogando)"},
            {"F2 (Assets)", "Renomear o arquivo ou pasta"},
            {"Del / Ctrl+D (Assets)", "Mandar para a Lixeira / duplicar arquivos"},
            {"Ctrl+A / Enter (Assets)", "Selecionar tudo / abrir"},
            {"Alt+setas, Backspace (Assets)", "Voltar, avançar, pasta de cima"},
            {"Ctrl+roda (Assets)", "Tamanho dos ícones"},
            {"Ctrl+S (Código)", "Salvar o script (o jogo rodando recarrega)"},
            {"Ctrl+Espaço (Código)", "Sugestões da API e do arquivo"},
            {"Ctrl+F / Ctrl+H / Ctrl+G (Código)", "Buscar / trocar / ir para a linha"},
            {"Ctrl+/ / Ctrl+D (Código)", "Comentar / duplicar linhas"},
            {"Alt+setas / Ctrl+Shift+K (Código)", "Mover / apagar linhas"},
        };
        if (ImGui::BeginTable("atalhos", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            for (const auto& [keys, action] : kShortcuts) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextColored(theme::kAccent, "%s", keys);
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(action);
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (ImGui::Button("Fechar", {ui::em(7.0f), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // ---- Sobre
    if (std::exchange(openAbout_, false)) {
        ImGui::OpenPopup(kAboutPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(kAboutPopup, nullptr, modalFlags)) {
        ImGui::TextColored(theme::kAccent, "izi");
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::Text("engine %s", "0.2.0");
        ImGui::TextDisabled("Engine 3D realista para jogos de câmera lateral.");
        ImGui::Spacing();
        const int sdl = SDL_GetVersion();
        ImGui::Text("SDL %d.%d.%d  ·  Dear ImGui %s  ·  GPU: %s", SDL_VERSIONNUM_MAJOR(sdl),
                    SDL_VERSIONNUM_MINOR(sdl), SDL_VERSIONNUM_MICRO(sdl), ImGui::GetVersion(),
                    app().renderDevice().backendName());
        ImGui::Spacing();
        if (ImGui::Button("Fechar", {ui::em(7.0f), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorLayer::drawExportModal() {
    Editor& ed = *editor_;
    Editor::ExportDraft& draft = ed.exportDraft();
    GameManifest& manifest = draft.manifest;
    const bool busy = ed.isExporting();
    const float labelWidth = ui::em(9.0f);
    const float fieldWidth = ui::em(24.0f);
    const auto label = [&](const char* text) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        ImGui::SameLine(labelWidth);
        ImGui::SetNextItemWidth(fieldWidth);
    };

    ImGui::TextDisabled("Gera uma pasta com o executável do jogo, pronta para distribuir.");
    ImGui::BeginDisabled(busy);

    ImGui::SeparatorText("Jogo");
    label("Nome");
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::InputText("##nome", &manifest.name);
    ImGui::SetItemTooltip("Título da janela e nome do executável");
    label("Cena inicial");
    if (draft.scenes.empty()) {
        ImGui::TextColored(theme::kWarning, "Salve uma cena no projeto primeiro.");
    } else if (ImGui::BeginCombo("##cena", manifest.startScene.empty() ? "(escolha)" : manifest.startScene.c_str())) {
        for (const std::string& scene : draft.scenes) {
            if (ImGui::Selectable(scene.c_str(), scene == manifest.startScene)) {
                manifest.startScene = scene;
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SeparatorText("Tela");
    label("Modo");
    int mode = manifest.fullscreen ? 0 : 1;
    if (ImGui::RadioButton("Tela cheia", mode == 0)) mode = 0;
    ImGui::SameLine();
    if (ImGui::RadioButton("Janela", mode == 1)) mode = 1;
    manifest.fullscreen = mode == 0;
    label("Tamanho da janela");
    int size[2] = {manifest.width, manifest.height};
    if (ImGui::InputInt2("##tamanho", size)) {
        manifest.width = std::clamp(size[0], 320, 16384);
        manifest.height = std::clamp(size[1], 240, 16384);
    }
    ImGui::SetItemTooltip("Usado fora da tela cheia. F11 ou Alt+Enter alternam durante o jogo.");
    label("Sincronia vertical");
    ImGui::Checkbox("##vsync", &manifest.vsync);
    ImGui::SetItemTooltip("Limita os quadros à taxa do monitor e evita cortes na imagem");

    ImGui::SeparatorText("Destino");
    label("Pasta");
    ImGui::SetNextItemWidth(fieldWidth - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputText("##destino", &draft.output);
    ImGui::SameLine();
    if (ImGui::Button("...", {ImGui::GetFrameHeight(), 0})) {
        ed.chooseExportFolder();
    }
    ImGui::SetItemTooltip("Escolher a pasta");
    ImGui::EndDisabled();

    // Conferências que dá para fazer antes de apertar o botão.
    std::error_code ec;
    const bool hasPlayer = std::filesystem::is_regular_file(Editor::playerExecutablePath(), ec);
    if (!hasPlayer) {
        ImGui::TextColored(theme::kError, "Player não encontrado ao lado do editor. Compile com IZI_BUILD_PLAYER.");
    }
    if (ed.isDirty() && !busy) {
        ImGui::TextColored(theme::kWarning, "A cena aberta tem alterações: ela será salva antes.");
    }

    // Resultado da última exportação.
    if (busy) {
        ImGui::Spacing();
        static constexpr const char* kDots[] = {"", ".", "..", "..."};
        ImGui::TextColored(theme::kAccent, "Exportando%s", kDots[static_cast<int>(ImGui::GetTime() * 3.0) % 4]);
    } else if (const auto& report = draft.report) {
        ImGui::Spacing();
        if (report->ok) {
            ImGui::TextColored(theme::kSuccess, "Pronto: %zu arquivos, %.1f MB.", report->files,
                               static_cast<double>(report->bytes) / (1024.0 * 1024.0));
            ImGui::TextDisabled("%s", report->executable.filename().string().c_str());
            if (!report->warnings.empty()) {
                ImGui::TextColored(theme::kWarning, "%zu aviso(s):", report->warnings.size());
                const float height = std::min(static_cast<float>(report->warnings.size()), 5.0f) *
                                         ImGui::GetTextLineHeightWithSpacing() + ui::em(0.5f);
                if (ImGui::BeginChild("##avisos", {labelWidth + fieldWidth, height}, ImGuiChildFlags_Borders)) {
                    for (const std::string& warning : report->warnings) {
                        ImGui::TextWrapped("%s", warning.c_str());
                    }
                }
                ImGui::EndChild();
            }
            if (ImGui::Button("Abrir pasta", {ui::em(7.0f), 0})) {
                ed.openInSystem(report->executable.parent_path());
            }
            ImGui::SameLine();
            if (ImGui::Button("Jogar", {ui::em(7.0f), 0})) {
                const std::string program = report->executable.string();
                const char* args[] = {program.c_str(), nullptr};
                if (SDL_Process* process = SDL_CreateProcess(args, false)) {
                    SDL_DestroyProcess(process); // o jogo segue sozinho
                } else {
                    ed.notify(std::string("Não foi possível abrir o jogo: ") + SDL_GetError(), true);
                }
            }
            ImGui::SetItemTooltip("Abre o jogo exportado, como um jogador abriria");
        } else {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + labelWidth + fieldWidth);
            ImGui::TextColored(theme::kError, "%s", report->error.c_str());
            ImGui::PopTextWrapPos();
        }
    }

    ImGui::Spacing();
    ImGui::Separator();
    const bool ready = !busy && hasPlayer && !manifest.startScene.empty() && !draft.output.empty();
    ImGui::BeginDisabled(!ready);
    ImGui::PushStyleColor(ImGuiCol_Button, theme::kAccent);
    if (ImGui::Button("Exportar", {ui::em(7.0f), 0})) {
        ed.startExport();
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Fechar", {ui::em(7.0f), 0}) || (ImGui::IsKeyPressed(ImGuiKey_Escape) && !busy)) {
        ImGui::CloseCurrentPopup();
    }
}

void EditorLayer::drawToasts() {
    const auto& toasts = editor_->toasts();
    if (toasts.empty()) {
        return;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float pad = ui::em(1.0f);
    float y = viewport->WorkPos.y + viewport->WorkSize.y - pad;
    const double now = ImGui::GetTime();

    int index = 0;
    for (auto it = toasts.rbegin(); it != toasts.rend(); ++it, ++index) {
        const float age = static_cast<float>(now - it->createdAt);
        const float alpha = std::clamp(std::min(age * 6.0f, (3.5f - age) * 2.0f), 0.0f, 1.0f);

        ImGui::SetNextWindowPos({viewport->WorkPos.x + viewport->WorkSize.x - pad, y}, ImGuiCond_Always, {1.0f, 1.0f});
        ImGui::SetNextWindowBgAlpha(0.92f * alpha);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ui::em(0.9f), ui::em(0.6f)});
        ImGui::PushStyleColor(ImGuiCol_Border, it->error ? theme::kError : theme::kAccentSoft);
        const std::string id = "##aviso" + std::to_string(index);
        ImGui::Begin(id.c_str(), nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking |
                         ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextColored(it->error ? theme::kError : theme::kAccent, it->error ? "!" : "•");
        ImGui::SameLine();
        ImGui::TextUnformatted(it->text.c_str());
        y -= ImGui::GetWindowHeight() + ui::em(0.4f);
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }
}

} // namespace izi::editor
