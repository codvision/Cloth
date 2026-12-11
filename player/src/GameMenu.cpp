#include "GameMenu.h"

#include <izi/core/Profiler.h>

#include <izi/app/Input.h>
#include <izi/app/Layer.h>
#include <izi/core/Log.h>
#include <izi/platform/Window.h>
#include <izi/render/RenderDevice.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string_view>
#include <vector>
#include <fstream>
#include <utility>

namespace {

constexpr ImGuiConfigFlags kNavigation = ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;

void applyStyle(ImGuiStyle& style) {
    ImGui::StyleColorsDark(&style);
    style.WindowRounding = 10.0f;
    style.FrameRounding = 6.0f;
    style.WindowPadding = {24.0f, 20.0f};
    style.FramePadding = {14.0f, 9.0f};
    style.ItemSpacing = {10.0f, 10.0f};
    style.WindowBorderSize = 0.0f;
    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg] = {0.07f, 0.08f, 0.10f, 0.94f};
    c[ImGuiCol_Button] = {0.16f, 0.18f, 0.22f, 1.0f};
    c[ImGuiCol_ButtonHovered] = {0.98f, 0.56f, 0.22f, 0.55f};
    c[ImGuiCol_ButtonActive] = {0.98f, 0.56f, 0.22f, 0.85f};
    c[ImGuiCol_NavCursor] = {0.98f, 0.56f, 0.22f, 1.0f};
    c[ImGuiCol_TableRowBgAlt] = {1.0f, 1.0f, 1.0f, 0.03f};
}

// "D, Seta direita" (ou "—" sem nada ligado) para um dispositivo.
std::string bindingsText(const izi::InputAction& action, bool gamepad) {
    std::string text;
    for (const std::string& binding : action.bindings) {
        if (izi::Input::isGamepadBinding(binding) == gamepad) {
            text += (text.empty() ? "" : ", ") + izi::Input::bindingLabel(binding);
        }
    }
    return text.empty() ? "—" : text;
}

// Texto que cabe no botão: o que não couber vira "..." (a lista inteira vai na dica).
std::string fitted(const std::string& text, float width) {
    const float room = width - ImGui::GetStyle().FramePadding.x * 2.0f;
    if (ImGui::CalcTextSize(text.c_str()).x <= room) {
        return text;
    }
    std::string cut = text;
    while (!cut.empty() && ImGui::CalcTextSize((cut + "...").c_str()).x > room) {
        cut.pop_back();
        while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80) {
            cut.pop_back(); // não corta um caractere UTF-8 ao meio
        }
        if (!cut.empty() && static_cast<unsigned char>(cut.back()) >= 0xC0) {
            cut.pop_back();
        }
    }
    return cut + "...";
}

} // namespace

GameMenu::GameMenu(izi::Window& window, izi::RenderDevice& device, std::string title,
                   std::filesystem::path preferencesFile)
    : preferencesFile_(std::move(preferencesFile)), title_(std::move(title)) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // nada de layout salvo ao lado do jogo
    io.ConfigFlags |= kNavigation;

    const float scale = window.contentScale();
    ImGuiStyle& style = ImGui::GetStyle();
    applyStyle(style);
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;

    const char* base = SDL_GetBasePath();
    const std::filesystem::path font =
        std::filesystem::path(base ? base : "") / "resources" / "fonts" / "Roboto-Medium.ttf";
    std::error_code ec;
    if (std::filesystem::exists(font, ec)) {
        io.Fonts->AddFontFromFileTTF(font.string().c_str(), 22.0f);
    } else {
        io.Fonts->AddFontDefault();
    }
    style.FontSizeBase = 22.0f;

    ImGui_ImplSDL3_InitForSDLGPU(window.handle());
    ImGui_ImplSDLGPU3_InitInfo info{};
    info.Device = device.handle();
    info.ColorTargetFormat = device.colorFormat();
    info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    ImGui_ImplSDLGPU3_Init(&info);
}

GameMenu::~GameMenu() {
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

void GameMenu::setProjectMap(const izi::InputMap& map) {
    projectMap_ = map;
    map_ = map;
    std::ifstream in(preferencesFile_);
    if (in) {
        const nlohmann::json prefs = nlohmann::json::parse(in, nullptr, false);
        if (prefs.is_object() && prefs.contains("controles")) {
            map_.applyPreferences(prefs["controles"]);
        }
    }
}

void GameMenu::savePreferences() {
    const nlohmann::json prefs = {{"controles", map_.differencesFrom(projectMap_)}};
    std::ofstream out(preferencesFile_, std::ios::binary | std::ios::trunc);
    out << prefs.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    if (!out) {
        izi::log::warn("Não foi possível salvar os controles em {}", preferencesFile_.string());
    }
}

void GameMenu::processEvent(const SDL_Event& event) {
    ImGui_ImplSDL3_ProcessEvent(&event);
}

void GameMenu::setNavigation(bool enabled) {
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags = enabled ? (io.ConfigFlags | kNavigation) : (io.ConfigFlags & ~kNavigation);
}

void GameMenu::finishCapture(izi::Input& input) {
    if (!capture_ || ImGui::GetFrameCount() <= capture_->sinceFrame) {
        return;
    }
    const bool cancel = capture_->gamepad ? input.pressed(SDL_GAMEPAD_BUTTON_START) || input.pressed(SDL_SCANCODE_ESCAPE)
                                          : input.pressed(SDL_SCANCODE_ESCAPE);
    if (cancel) {
        capture_.reset();
        setNavigation(true);
        return;
    }
    const auto binding = input.capturedBinding();
    if (!binding || izi::Input::isGamepadBinding(*binding) != capture_->gamepad) {
        return;
    }
    // Teclado: a tecla nova substitui as teclas da ação. Controle: um botão substitui os
    // botões e um analógico substitui os analógicos (o direcional continua andando se a
    // pessoa só trocou o analógico, e vice-versa).
    izi::InputAction& action = map_.actions[capture_->action];
    const bool axis = binding->starts_with("eixo:");
    std::erase_if(action.bindings, [&](const std::string& existing) {
        if (izi::Input::isGamepadBinding(existing) != capture_->gamepad) {
            return false;
        }
        return !capture_->gamepad || existing.starts_with("eixo:") == axis;
    });
    action.bindings.push_back(*binding);
    notice_.clear();
    for (const izi::InputAction& other : map_.actions) {
        if (&other != &action &&
            std::find(other.bindings.begin(), other.bindings.end(), *binding) != other.bindings.end()) {
            notice_ += (notice_.empty() ? "" : ", ") + other.label;
        }
    }
    if (!notice_.empty()) {
        notice_ = izi::Input::bindingLabel(*binding) + " também é usada em: " + notice_;
    }
    savePreferences();
    capture_.reset();
    setNavigation(true);
}

GameMenu::Result GameMenu::update(izi::Input& input, izi::Window& window, bool developer, bool gpuTiming) {
    Result result;
    drew_ = false;
    const bool toggle = input.pressed(SDL_SCANCODE_ESCAPE) || input.pressed(SDL_GAMEPAD_BUTTON_START);
    if (capture_) {
        finishCapture(input); // Esc/Start aqui cancelam a troca, não fecham o menu
    } else if (toggle) {
        if (!open_) {
            open_ = true;
            page_ = Page::Main;
            focusFirst_ = true;
            notice_.clear();
        } else if (page_ == Page::Controls) {
            page_ = Page::Main;
            focusFirst_ = true;
        } else {
            open_ = false;
            result.paused = true; // o quadro em que o menu fecha ainda é de menu
            return result;
        }
    } else if (open_ && page_ == Page::Controls && input.pressed(SDL_GAMEPAD_BUTTON_EAST)) {
        page_ = Page::Main; // B / Círculo volta
        focusFirst_ = true;
    }
    if (!open_ && !stats_) {
        return result;
    }
    result.paused = open_;

    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (stats_) {
        drawStats(gpuTiming);
    }
    if (open_) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::GetBackgroundDrawList()->AddRectFilled(
            viewport->Pos, {viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y},
            IM_COL32(0, 0, 0, 140));
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
        constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::Begin("##menu", nullptr, kFlags)) {
            if (page_ == Page::Main) {
                drawMain(window, developer, result);
            } else {
                drawControls();
            }
        }
        ImGui::End();
    }
    ImGui::Render();
    drew_ = true;
    return result; // fechou agora ("Continuar"): este quadro ainda é de menu, o A não pula
}

void GameMenu::drawMain(izi::Window& window, bool developer, Result& result) {
    const float width = ImGui::GetFontSize() * 14.0f;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
    ImGui::TextUnformatted(title_.c_str());
    ImGui::PopFont();
    ImGui::TextDisabled("Pausado");
    ImGui::Spacing();
    if (std::exchange(focusFirst_, false)) {
        ImGui::SetKeyboardFocusHere();
    }
    if (ImGui::Button("Continuar", {width, 0})) {
        open_ = false;
    }
    if (ImGui::Button("Controles", {width, 0})) {
        page_ = Page::Controls;
        focusFirst_ = true;
        notice_.clear();
    }
    const std::string fullscreen = std::string("Tela cheia: ") + (window.isFullscreen() ? "sim" : "não");
    if (ImGui::Button(fullscreen.c_str(), {width, 0})) {
        window.setFullscreen(!window.isFullscreen());
    }
    if (developer && ImGui::Button("Reiniciar fase", {width, 0})) {
        result.restart = true;
        open_ = false;
    }
    if (ImGui::Button("Sair do jogo", {width, 0})) {
        result.quit = true;
    }
}

void GameMenu::drawControls() {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
    ImGui::TextUnformatted("Controles");
    ImGui::PopFont();
    ImGui::TextDisabled(capture_ ? (capture_->gamepad ? "Aperte o botão novo. Start cancela."
                                                      : "Aperte a tecla nova. Esc cancela.")
                                 : "Escolha uma ação e aperte a tecla ou o botão novo.");
    ImGui::Spacing();

    const float cell = ImGui::GetFontSize() * 14.0f;
    if (ImGui::BeginTable("controles", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Ação");
        ImGui::TableSetupColumn("Teclado");
        ImGui::TableSetupColumn("Controle");
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < map_.actions.size(); ++i) {
            const izi::InputAction& action = map_.actions[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(action.label.c_str());
            for (const bool gamepad : {false, true}) {
                ImGui::TableNextColumn();
                const bool waiting = capture_ && capture_->action == i && capture_->gamepad == gamepad;
                std::string label = waiting ? (gamepad ? "Aperte um botão..." : "Aperte uma tecla...")
                                            : fitted(bindingsText(action, gamepad), cell);
                label += gamepad ? "##pad" : "##tecla";
                if (waiting) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive]);
                }
                if (i == 0 && !gamepad && std::exchange(focusFirst_, false)) {
                    ImGui::SetKeyboardFocusHere();
                }
                if (ImGui::Button(label.c_str(), {cell, 0}) && !capture_) {
                    capture_ = Capture{i, gamepad, ImGui::GetFrameCount()};
                    setNavigation(false); // o próximo aperto é a tecla nova, não navegação
                }
                if (waiting) {
                    ImGui::PopStyleColor();
                }
                if (!waiting) {
                    ImGui::SetItemTooltip("%s", bindingsText(action, gamepad).c_str());
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (!notice_.empty()) {
        ImGui::TextColored({0.98f, 0.78f, 0.30f, 1.0f}, "%s", notice_.c_str());
    }
    ImGui::Spacing();
    if (ImGui::Button("Restaurar padrão")) {
        map_ = projectMap_;
        notice_.clear();
        savePreferences();
    }
    ImGui::SameLine();
    if (ImGui::Button("Voltar")) {
        page_ = Page::Main;
        focusFirst_ = true;
    }
}

void GameMenu::drawStats(bool gpuTiming) {
    namespace profiler = izi::profiler;
    constexpr std::size_t kFrames = 60;
    const auto& frames = profiler::history();
    ImGui::SetNextWindowPos({8.0f, 8.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.72f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##desempenho", nullptr, kFlags) && !frames.empty()) {
        const profiler::FrameStats stats = profiler::frameStats(frames, kFrames);
        ImGui::Text("%.0f FPS   %.2f ms", 1000.0 / std::max(stats.averageMs, 0.001), stats.averageMs);
        ImGui::TextDisabled("1%% mais lentos %.2f ms   máx %.2f ms", stats.worstPercentMs, stats.maxMs);
        ImGui::Separator();
        for (const profiler::ZoneSummary& zone : profiler::averageZones(frames, kFrames)) {
            if (zone.depth > 1 || zone.ms < 0.05) {
                continue;
            }
            ImGui::TextUnformatted(std::string(static_cast<std::size_t>(zone.depth) * 2, ' ').append(zone.name).c_str());
            ImGui::SameLine(ImGui::GetFontSize() * 13.0f);
            ImGui::Text("%6.2f ms", zone.ms);
        }
        ImGui::Separator();
        if (!gpuTiming) {
            ImGui::TextDisabled("F4: medir a GPU por etapa");
        } else {
            std::vector<profiler::GpuPass> passes;
            std::size_t measured = 0;
            for (std::size_t i = frames.size() > kFrames ? frames.size() - kFrames : 0; i < frames.size(); ++i) {
                if (frames[i].gpu.empty()) {
                    continue;
                }
                ++measured;
                for (const profiler::GpuPass& pass : frames[i].gpu) {
                    auto it = std::find_if(passes.begin(), passes.end(), [&](const profiler::GpuPass& p) {
                        return std::string_view(p.name) == pass.name;
                    });
                    if (it == passes.end()) {
                        passes.push_back({pass.name, 0.0});
                        it = passes.end() - 1;
                    }
                    it->ms += pass.ms;
                }
            }
            ImGui::TextUnformatted("GPU (F4 desliga)");
            for (const profiler::GpuPass& pass : passes) {
                ImGui::TextUnformatted((std::string("  ") + pass.name).c_str());
                ImGui::SameLine(ImGui::GetFontSize() * 13.0f);
                ImGui::Text("%6.2f ms", pass.ms / static_cast<double>(std::max<std::size_t>(measured, 1)));
            }
        }
    }
    ImGui::End();
}

void GameMenu::render(const izi::FrameContext& frame) {
    if (!drew_) {
        return;
    }
    ImDrawData* drawData = ImGui::GetDrawData();
    ImGui_ImplSDLGPU3_PrepareDrawData(drawData, frame.commandBuffer);
    SDL_GPUColorTargetInfo target{};
    target.texture = frame.swapchain;
    target.load_op = SDL_GPU_LOADOP_LOAD; // por cima da cena
    target.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(frame.commandBuffer, &target, 1, nullptr);
    ImGui_ImplSDLGPU3_RenderDrawData(drawData, frame.commandBuffer, pass);
    SDL_EndGPURenderPass(pass);
}
