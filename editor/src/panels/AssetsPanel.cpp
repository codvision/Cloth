#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/asset/ModelLoader.h>
#include <izi/audio/AudioClip.h>
#include <izi/asset/Project.h>
#include <izi/core/Text.h>
#include <izi/render/AssetManager.h>
#include <izi/scene/SceneSerializer.h>

#include <SDL3/SDL_misc.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <format>
#include <optional>
#include <system_error>

namespace izi::editor {

namespace fs = std::filesystem;

namespace {

enum class Kind { Folder, Model, Prefab, Scene, Image, Audio, Script, Other };

Kind kindOf(const fs::path& path, bool directory) {
    if (directory) {
        return Kind::Folder;
    }
    if (isModelFile(path)) {
        return Kind::Model;
    }
    if (isAudioFile(path)) {
        return Kind::Audio;
    }
    if (path.extension() == ".lua") {
        return Kind::Script;
    }
    if (path.extension() == SceneSerializer::kFileExtension) {
        return Kind::Scene;
    }
    if (path.extension() == SceneSerializer::kPrefabExtension) {
        return Kind::Prefab;
    }
    if (isImageFile(path)) {
        return Kind::Image;
    }
    return Kind::Other;
}

ImVec4 kindColor(Kind kind) {
    switch (kind) {
    case Kind::Folder: return {0.90f, 0.72f, 0.36f, 1.0f};
    case Kind::Model:  return {0.45f, 0.70f, 0.95f, 1.0f};
    case Kind::Prefab: return {0.72f, 0.56f, 0.98f, 1.0f};
    case Kind::Scene:  return theme::kAccent;
    case Kind::Image:  return {0.55f, 0.82f, 0.55f, 1.0f};
    case Kind::Audio:  return {0.36f, 0.82f, 0.80f, 1.0f};
    case Kind::Script: return {0.95f, 0.82f, 0.36f, 1.0f};
    case Kind::Other:  return theme::kTextMuted;
    }
    return theme::kTextMuted;
}

// Ícones vetoriais simples (escalam com o DPI, sem arquivos de imagem).
void drawKindIcon(ImDrawList* dl, Kind kind, ImVec2 c, float s) {
    const ImU32 col = ui::color(kindColor(kind));
    const ImU32 dim = ui::color(kindColor(kind), 0.35f);
    const float t = std::max(1.0f, s * 0.06f);
    switch (kind) {
    case Kind::Folder: {
        const ImVec2 a{c.x - s * 0.5f, c.y - s * 0.3f};
        const ImVec2 b{c.x + s * 0.5f, c.y + s * 0.38f};
        dl->AddRectFilled({a.x, a.y - s * 0.1f}, {a.x + s * 0.4f, a.y + s * 0.05f}, col, s * 0.05f);
        dl->AddRectFilled(a, b, col, s * 0.06f);
        dl->AddRectFilled({a.x, a.y + s * 0.12f}, b, ui::color(kindColor(kind), 0.8f), s * 0.06f);
        break;
    }
    case Kind::Model: {
        // Cubo em perspectiva.
        const float r = s * 0.42f;
        const ImVec2 top{c.x, c.y - r};
        const ImVec2 left{c.x - r * 0.87f, c.y - r * 0.5f};
        const ImVec2 right{c.x + r * 0.87f, c.y - r * 0.5f};
        const ImVec2 mid{c.x, c.y};
        const ImVec2 bl{c.x - r * 0.87f, c.y + r * 0.5f};
        const ImVec2 br{c.x + r * 0.87f, c.y + r * 0.5f};
        const ImVec2 bottom{c.x, c.y + r};
        dl->AddQuadFilled(top, right, mid, left, col);
        dl->AddQuadFilled(left, mid, bottom, bl, ui::color(kindColor(kind), 0.7f));
        dl->AddQuadFilled(mid, right, br, bottom, ui::color(kindColor(kind), 0.5f));
        break;
    }
    case Kind::Prefab: {
        // Três peças empilhadas: um "grupo pronto" de entidades.
        const float w = s * 0.34f;
        const float h = s * 0.22f;
        const ImVec2 base{c.x, c.y + s * 0.12f};
        dl->AddRectFilled({base.x - w * 1.05f, base.y}, {base.x - w * 0.05f, base.y + h * 1.5f}, col, s * 0.04f);
        dl->AddRectFilled({base.x + w * 0.05f, base.y}, {base.x + w * 1.05f, base.y + h * 1.5f},
                          ui::color(kindColor(kind), 0.7f), s * 0.04f);
        dl->AddRectFilled({base.x - w * 0.5f, base.y - h * 1.6f}, {base.x + w * 0.5f, base.y - h * 0.1f},
                          ui::color(kindColor(kind), 0.85f), s * 0.04f);
        dl->AddRect({c.x - s * 0.47f, c.y - s * 0.42f}, {c.x + s * 0.47f, c.y + s * 0.47f}, dim,
                    s * 0.08f, 0, t);
        break;
    }
    case Kind::Scene: {
        const ImVec2 a{c.x - s * 0.45f, c.y - s * 0.35f};
        const ImVec2 b{c.x + s * 0.45f, c.y + s * 0.35f};
        dl->AddRectFilled(a, b, dim, s * 0.08f);
        dl->AddRect(a, b, col, s * 0.08f, 0, t);
        // Montanhas e sol: "uma cena".
        dl->AddTriangleFilled({a.x + s * 0.05f, b.y - s * 0.05f}, {c.x - s * 0.1f, c.y - s * 0.1f},
                              {c.x + s * 0.15f, b.y - s * 0.05f}, col);
        dl->AddTriangleFilled({c.x - s * 0.05f, b.y - s * 0.05f}, {c.x + s * 0.2f, c.y + s * 0.02f},
                              {b.x - s * 0.05f, b.y - s * 0.05f}, ui::color(kindColor(kind), 0.7f));
        dl->AddCircleFilled({b.x - s * 0.17f, a.y + s * 0.17f}, s * 0.08f, col);
        break;
    }
    case Kind::Image: {
        const ImVec2 a{c.x - s * 0.4f, c.y - s * 0.4f};
        const ImVec2 b{c.x + s * 0.4f, c.y + s * 0.4f};
        dl->AddRect(a, b, col, s * 0.05f, 0, t);
        dl->AddTriangleFilled({a.x + s * 0.08f, b.y - s * 0.08f}, {c.x, c.y - s * 0.05f},
                              {b.x - s * 0.08f, b.y - s * 0.08f}, dim);
        dl->AddCircleFilled({c.x + s * 0.15f, c.y - s * 0.18f}, s * 0.08f, col);
        break;
    }
    case Kind::Script: {
        // Folha com chaves de código: "{ }".
        const ImVec2 a{c.x - s * 0.36f, c.y - s * 0.44f};
        const ImVec2 b{c.x + s * 0.36f, c.y + s * 0.44f};
        dl->AddRectFilled(a, b, dim, s * 0.06f);
        dl->AddRect(a, b, col, s * 0.06f, 0, t);
        const float h = s * 0.2f;
        const float w = s * 0.1f;
        // side = -1: "{" (ponta para fora à esquerda); side = +1: "}".
        for (const float side : {-1.0f, 1.0f}) {
            const float x = c.x + side * s * 0.12f;
            const float end = x - side * w * 0.8f; // as pontas de cima e de baixo voltam para dentro
            const ImVec2 pts[] = {{end, c.y - h},          {x, c.y - h * 0.8f}, {x, c.y - h * 0.2f},
                                  {x + side * w, c.y},     {x, c.y + h * 0.2f}, {x, c.y + h * 0.8f},
                                  {end, c.y + h}};
            dl->AddPolyline(pts, 7, col, 0, t * 1.2f);
        }
        break;
    }
    case Kind::Audio: {
        // Forma de onda: barras de alturas diferentes.
        static constexpr float kBars[] = {0.25f, 0.55f, 0.85f, 0.45f, 0.7f, 0.3f, 0.5f};
        const float step = s * 0.13f;
        const float x0 = c.x - step * 3.0f;
        for (int i = 0; i < 7; ++i) {
            const float h = s * 0.42f * kBars[i];
            const float x = x0 + step * static_cast<float>(i);
            dl->AddRectFilled({x - step * 0.3f, c.y - h}, {x + step * 0.3f, c.y + h}, i % 2 ? dim : col,
                              step * 0.3f);
        }
        break;
    }
    case Kind::Other: {
        const ImVec2 a{c.x - s * 0.32f, c.y - s * 0.42f};
        const ImVec2 b{c.x + s * 0.32f, c.y + s * 0.42f};
        dl->AddRect(a, b, col, s * 0.05f, 0, t);
        for (int i = 0; i < 3; ++i) {
            const float y = a.y + s * (0.2f + 0.18f * static_cast<float>(i));
            dl->AddLine({a.x + s * 0.12f, y}, {b.x - s * 0.12f, y}, dim, t);
        }
        break;
    }
    }
}



} // namespace

void AssetsPanel::scan(const fs::path& root) {
    items_.clear();
    std::error_code ec;
    const fs::path folder = root / folder_;
    for (const auto& entry : fs::directory_iterator(folder, fs::directory_options::skip_permission_denied, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with(".") || name == project::kProjectFileName) {
            continue;
        }
        const bool directory = entry.is_directory(ec);
        if ((directory && project::isIgnoredFolder(name)) || (!directory && name.ends_with(".tmp"))) {
            continue;
        }
        items_.push_back({entry.path(), name, directory});
    }
    std::sort(items_.begin(), items_.end(), [](const Item& a, const Item& b) {
        if (a.directory != b.directory) {
            return a.directory;
        }
        return text::foldForSearch(a.name) < text::foldForSearch(b.name);
    });
}

void AssetsPanel::draw(Editor& editor, bool* open) {
    if (!ImGui::Begin(window::kAssets, open)) {
        ImGui::End();
        return;
    }
    const fs::path& root = editor.projectRoot();
    if (root != lastRoot_) {
        lastRoot_ = root;
        folder_.clear();
        nextScan_ = 0.0;
    }
    std::error_code ec;
    if (!folder_.empty() && !fs::is_directory(root / folder_, ec)) {
        folder_.clear();
    }
    const double now = ImGui::GetTime();
    if (now >= nextScan_) {
        scan(root);
        nextScan_ = now + 2.0; // pega arquivos novos sem pesar
    }
    auto changeFolder = [&](fs::path folder) {
        folder_ = std::move(folder);
        nextScan_ = 0.0;
    };

    // ---- Barra: caminho clicável, busca, ações
    const auto info = project::open(root);
    const std::string projectName = info ? info->name : root.filename().string();
    if (ImGui::SmallButton(projectName.c_str())) {
        changeFolder({});
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s%s", root.string().c_str(),
                          info ? "" : "\n(sem projeto.izproject: use Arquivo > Novo projeto)");
    }
    fs::path partial;
    for (const fs::path& part : folder_) {
        partial /= part;
        ImGui::SameLine(0, ui::em(0.2f));
        ImGui::TextDisabled("/");
        ImGui::SameLine(0, ui::em(0.2f));
        const std::string label = part.string() + "##" + partial.generic_string();
        if (ImGui::SmallButton(label.c_str())) {
            changeFolder(partial);
        }
    }

    const float buttons = ui::em(12.5f);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + ui::em(1.0f),
                             ImGui::GetWindowContentRegionMax().x - buttons - ui::em(12.0f)));
    ImGui::SetNextItemWidth(ui::em(11.0f));
    ImGui::InputTextWithHint("##filtro", "Buscar...", &filter_);
    ImGui::SameLine();
    if (ImGui::Button("Importar...")) {
        editor.importModel();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Copia um modelo .glb/.gltf para a pasta modelos/ do projeto");
    }
    ImGui::SameLine();
    if (ImGui::Button("Atualizar")) {
        editor.assets().refresh();
        nextScan_ = 0.0;
    }
    ImGui::Separator();

    // ---- Grade de itens
    ImGui::BeginChild("##itens", {0, 0}, ImGuiChildFlags_None);
    const float tile = ui::em(6.0f);
    const float iconSize = ui::em(2.6f);
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + spacing) /
                                                     (tile + spacing)));
    int column = 0;
    int shown = 0;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    std::optional<fs::path> enter;
    for (const Item& item : items_) {
        if (!text::containsFolded(item.name, filter_)) {
            continue;
        }
        ++shown;
        const Kind kind = kindOf(item.path, item.directory);
        const std::string relative = project::relativeAssetPath(root, item.path);

        ImGui::PushID(item.name.c_str());
        if (column > 0) {
            ImGui::SameLine();
        }
        const ImVec2 start = ImGui::GetCursorScreenPos();
        ImGui::Selectable("##tile", false, ImGuiSelectableFlags_AllowDoubleClick,
                          {tile, tile + ImGui::GetTextLineHeight()});
        const bool hovered = ImGui::IsItemHovered();
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            switch (kind) {
            case Kind::Folder: enter = folder_ / item.name; break;
            case Kind::Scene:  editor.openScenePath(item.path); break;
            case Kind::Model:  editor.createModelEntity(relative, editor.spawnPoint()); break;
            case Kind::Prefab: editor.instantiatePrefabAt(relative, editor.spawnPoint()); break;
            case Kind::Audio:
                if (editor.isPreviewing(relative)) {
                    editor.stopPreview();
                } else {
                    editor.previewAudio(relative);
                }
                break;
            case Kind::Script: editor.openInSystem(item.path); break;
            default:           editor.openInSystem(item.path); break;
            }
        }
        if (hovered) {
            if (kind == Kind::Audio) {
                const auto clip = editor.assets().audioClip(relative);
                ImGui::SetTooltip("%s\n%s", relative.c_str(),
                                  clip ? std::format("{:.2f} s · {} · {} Hz\nClique duplo para ouvir",
                                                     clip->duration(), clip->channels == 2 ? "estéreo" : "mono",
                                                     clip->sampleRate).c_str()
                                       : "Não foi possível ler o arquivo");
            } else {
                ImGui::SetTooltip("%s", relative.c_str());
            }
        }
        if ((kind == Kind::Model || kind == Kind::Prefab || kind == Kind::Audio || kind == Kind::Script) &&
            ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(ui::kAssetPayload, relative.c_str(), relative.size() + 1);
            drawKindIcon(ImGui::GetWindowDrawList(), kind,
                         ImGui::GetCursorScreenPos() + ImVec2(iconSize * 0.5f, iconSize * 0.5f),
                         iconSize * 0.8f);
            ImGui::Dummy({iconSize, iconSize});
            ImGui::SameLine();
            ImGui::TextUnformatted(item.name.c_str());
            ImGui::TextDisabled(kind == Kind::Script ? "Solte numa entidade para anexar" : "Solte na cena para criar");
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginPopupContextItem("##menu")) {
            if (kind == Kind::Folder && ImGui::MenuItem("Abrir")) {
                enter = folder_ / item.name;
            }
            if (kind == Kind::Scene && ImGui::MenuItem("Abrir cena")) {
                editor.openScenePath(item.path);
            }
            if (kind == Kind::Model && ImGui::MenuItem("Criar na cena")) {
                editor.createModelEntity(relative, editor.spawnPoint());
            }
            if (kind == Kind::Prefab && ImGui::MenuItem("Instanciar na cena")) {
                editor.instantiatePrefabAt(relative, editor.spawnPoint());
            }
            if (kind == Kind::Script && ImGui::MenuItem("Editar")) {
                editor.openInSystem(item.path);
            }
            if (kind == Kind::Audio) {
                if (editor.isPreviewing(relative) ? ImGui::MenuItem("Parar") : ImGui::MenuItem("Ouvir")) {
                    if (editor.isPreviewing(relative)) {
                        editor.stopPreview();
                    } else {
                        editor.previewAudio(relative);
                    }
                }
                if (ImGui::MenuItem("Criar som na cena")) {
                    editor.createSoundEntity(relative, editor.spawnPoint());
                }
            }
            if (ImGui::MenuItem("Mostrar no gerenciador de arquivos")) {
                editor.openInSystem(item.directory ? item.path : item.path.parent_path());
            }
            ImGui::EndPopup();
        }

        drawKindIcon(dl, kind, {start.x + tile * 0.5f, start.y + tile * 0.42f}, iconSize);
        if (kind == Kind::Audio && editor.isPreviewing(relative)) {
            // Tocando agora: moldura na cor de destaque e um "play" no canto.
            dl->AddRect(start, {start.x + tile, start.y + tile + ImGui::GetTextLineHeight()},
                        ui::color(theme::kAccent), ui::em(0.3f), 0, ui::em(0.1f));
            ui::drawIcon(dl, ui::Icon::Play, {start.x + tile - ui::em(0.8f), start.y + ui::em(0.8f)},
                         ui::em(0.45f), ui::color(theme::kAccent));
        }
        // Nome centralizado, cortado se for longo.
        // Cenas e prefabs: o ícone já diz o tipo, então a extensão sai do nome.
        std::string label = (kind == Kind::Scene || kind == Kind::Prefab || kind == Kind::Audio || kind == Kind::Script)
                                ? item.path.stem().string()
                                : item.name;
        const float maxWidth = tile - ui::em(0.3f);
        if (ImGui::CalcTextSize(label.c_str()).x > maxWidth) {
            while (label.size() > 1 && ImGui::CalcTextSize((label + "…").c_str()).x > maxWidth) {
                label.pop_back();
                while (!label.empty() && (static_cast<unsigned char>(label.back()) & 0xC0) == 0x80) {
                    label.pop_back(); // não corta um caractere UTF-8 ao meio
                }
            }
            label += "…";
        }
        const float textWidth = ImGui::CalcTextSize(label.c_str()).x;
        dl->AddText({start.x + (tile - textWidth) * 0.5f, start.y + tile * 0.82f},
                    ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
        ImGui::PopID();
        column = (column + 1) % columns;
    }

    if (shown == 0) {
        ImGui::Spacing();
        ImGui::TextDisabled(items_.empty() ? "Pasta vazia. Use \"Importar...\" para trazer modelos e sons."
                                           : "Nada encontrado.");
    }
    ImGui::EndChild();
    ImGui::End();

    if (enter) {
        changeFolder(*enter);
    }
}

} // namespace izi::editor
