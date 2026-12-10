#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/render/ColorGrading.h>
#include <izi/render/EnvironmentMap.h>
#include <izi/asset/ModelLoader.h>
#include <izi/audio/AudioClip.h>
#include <izi/asset/Project.h>
#include <izi/asset/ProjectFiles.h>
#include <izi/core/Text.h>
#include <izi/render/AssetManager.h>
#include <izi/scene/SceneSerializer.h>

#include <imgui_stdlib.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <format>
#include <optional>
#include <system_error>

namespace izi::editor {

namespace fs = std::filesystem;

namespace {

enum class Kind { Folder, Model, Prefab, Scene, Image, Audio, Script, Lut, Other };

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
    if (isImageFile(path) || ibl::isPanoramaFile(path)) {
        return Kind::Image;
    }
    if (grading::isLutFile(path)) {
        return Kind::Lut;
    }
    return Kind::Other;
}

ImVec4 kindColor(Kind kind) {
    switch (kind) {
    case Kind::Folder: return {0.90f, 0.72f, 0.36f, 1.0f};
    case Kind::Model:  return {0.45f, 0.70f, 0.95f, 1.0f};
    case Kind::Prefab: return theme::kPrefab;
    case Kind::Scene:  return theme::kAccent;
    case Kind::Image:  return {0.55f, 0.82f, 0.55f, 1.0f};
    case Kind::Audio:  return {0.36f, 0.82f, 0.80f, 1.0f};
    case Kind::Script: return {0.95f, 0.82f, 0.36f, 1.0f};
    case Kind::Lut:    return {0.85f, 0.55f, 0.90f, 1.0f};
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
    case Kind::Lut: {
        // Três faixas de cor sobrepostas: "uma tabela de cores".
        const float r = s * 0.2f;
        dl->AddCircleFilled({c.x, c.y - r * 0.7f}, r, ui::color({0.95f, 0.40f, 0.40f, 1.0f}, 0.85f));
        dl->AddCircleFilled({c.x - r * 0.7f, c.y + r * 0.5f}, r, ui::color({0.40f, 0.85f, 0.45f, 1.0f}, 0.85f));
        dl->AddCircleFilled({c.x + r * 0.7f, c.y + r * 0.5f}, r, ui::color({0.40f, 0.55f, 0.95f, 1.0f}, 0.85f));
        dl->AddRect({c.x - s * 0.42f, c.y - s * 0.42f}, {c.x + s * 0.42f, c.y + s * 0.42f}, col, s * 0.05f, 0, t);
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

const char* kindLabel(Kind kind) {
    switch (kind) {
    case Kind::Folder: return "Pasta";
    case Kind::Model:  return "Modelo 3D";
    case Kind::Prefab: return "Prefab";
    case Kind::Scene:  return "Cena";
    case Kind::Image:  return "Imagem";
    case Kind::Audio:  return "Som";
    case Kind::Script: return "Script Lua";
    case Kind::Lut:    return "Tabela de cor (LUT)";
    case Kind::Other:  return "Arquivo";
    }
    return "Arquivo";
}

// Payload de arrastar conforme o tipo: modelos, prefabs, sons e scripts vão para a cena,
// a hierarquia e o inspetor; pastas e outros arquivos só para pastas.
const char* payloadFor(Kind kind) {
    switch (kind) {
    case Kind::Folder: return ui::kFolderPayload;
    case Kind::Model:
    case Kind::Prefab:
    case Kind::Audio:
    case Kind::Script: return ui::kAssetPayload;
    default:           return ui::kFilePayload;
    }
}

std::string formatSize(std::uintmax_t bytes) {
    if (bytes < 1024) {
        return std::format("{} B", bytes);
    }
    const char* units[] = {"KB", "MB", "GB"};
    double value = static_cast<double>(bytes) / 1024.0;
    int unit = 0;
    while (value >= 1024.0 && unit < 2) {
        value /= 1024.0;
        ++unit;
    }
    return std::format("{:.1f} {}", value, units[unit]);
}

std::string formatTime(fs::file_time_type time) {
    if (time == fs::file_time_type{}) {
        return {};
    }
    // Conversão portátil (o MSVC não tem file_clock::to_sys): mesma distância de "agora".
    const auto system = std::chrono::system_clock::now() +
                        std::chrono::duration_cast<std::chrono::system_clock::duration>(
                            time - fs::file_time_type::clock::now());
    const std::time_t seconds = std::chrono::system_clock::to_time_t(system);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%d/%m/%Y %H:%M", &local);
    return buffer;
}

// Corta o texto com "…" para caber na largura (sem partir um caractere UTF-8).
std::string fitText(std::string label, float maxWidth) {
    if (ImGui::CalcTextSize(label.c_str()).x <= maxWidth) {
        return label;
    }
    while (label.size() > 1 && ImGui::CalcTextSize((label + "…").c_str()).x > maxWidth) {
        label.pop_back();
        while (!label.empty() && (static_cast<unsigned char>(label.back()) & 0xC0) == 0x80) {
            label.pop_back();
        }
    }
    return label + "…";
}

// Nome mostrado: cenas, prefabs, sons e scripts sem a extensão (o ícone já diz o tipo).
std::string displayName(const fs::path& path, Kind kind) {
    if (kind == Kind::Scene || kind == Kind::Prefab || kind == Kind::Audio || kind == Kind::Script) {
        return text::fromPath(path.stem());
    }
    return text::fromPath(path.filename());
}

bool contains(const std::vector<fs::path>& list, const fs::path& path) {
    return std::find(list.begin(), list.end(), path) != list.end();
}

// `inner` está dentro de `outer` (ou é a própria)?
bool isInside(const fs::path& inner, const fs::path& outer) {
    auto o = outer.begin();
    auto i = inner.begin();
    for (; o != outer.end(); ++o, ++i) {
        if (i == inner.end() || *i != *o) {
            return false;
        }
    }
    return true;
}

// Seleciona o nome sem a extensão quando a edição começa (como no Explorer).
int renameCallback(ImGuiInputTextCallbackData* data) {
    auto* select = static_cast<int*>(data->UserData);
    if (*select >= 0) {
        data->SelectionStart = 0;
        data->SelectionEnd = std::min(*select, data->BufTextLen);
        data->CursorPos = data->SelectionEnd;
        *select = -1;
    }
    return 0;
}

constexpr const char* kDeletePopup = "Mover para a Lixeira?";
constexpr double kSpringDelay = 0.8; // segundos sobre uma pasta, arrastando, para entrar nela

} // namespace

struct AssetsPanel::Frame {
    fs::path root;
    std::optional<fs::path> navigateTo;   // relativo
    std::vector<fs::path> moveSources;    // absolutos
    fs::path moveTarget;
    bool rescan = false;
    bool anyItemHovered = false;
    int renameSelection = -1;             // bytes do nome a selecionar ao começar a renomear
};

// ---------------------------------------------------------------------------
// Leitura das pastas
// ---------------------------------------------------------------------------
void AssetsPanel::scan(const fs::path& root) {
    items_.clear();
    std::error_code ec;
    auto add = [&](const fs::path& path, std::string location) {
        Item item;
        item.path = path;
        item.name = text::fromPath(path.filename());
        item.location = std::move(location);
        item.directory = fs::is_directory(path, ec);
        if (!item.directory) {
            const auto size = fs::file_size(path, ec);
            item.size = ec ? 0 : size;
        }
        const auto time = fs::last_write_time(path, ec);
        item.modified = ec ? fs::file_time_type{} : time;
        items_.push_back(std::move(item));
    };
    if (!filter_.empty()) {
        for (const fs::path& relative : project::search(root, filter_, 400)) {
            add(root / relative, text::fromPathGeneric(relative.parent_path()));
        }
    } else {
        for (const auto& entry :
             fs::directory_iterator(root / folder_, fs::directory_options::skip_permission_denied, ec)) {
            const std::string name = text::fromPath(entry.path().filename());
            if (name.starts_with(".") || name == project::kProjectFileName) {
                continue;
            }
            const bool directory = entry.is_directory(ec);
            if ((directory && project::isIgnoredFolder(name)) || (!directory && name.ends_with(".tmp"))) {
                continue;
            }
            add(entry.path(), {});
        }
    }
    scannedFilter_ = filter_;
    sortItems();
    // Some da seleção o que não existe mais (apagado ou movido fora do editor).
    std::erase_if(selection_, [&](const fs::path& path) { return !fs::exists(path, ec); });
}

void AssetsPanel::sortItems() {
    const int column = sortColumn_;
    const bool ascending = sortAscending_;
    std::stable_sort(items_.begin(), items_.end(), [column, ascending](const Item& a, const Item& b) {
        if (a.directory != b.directory) {
            return a.directory; // pastas sempre primeiro
        }
        const auto byName = [&] { return text::foldForSearch(a.name) < text::foldForSearch(b.name); };
        const auto byNameDesc = [&] { return text::foldForSearch(b.name) < text::foldForSearch(a.name); };
        switch (column) {
        case 1: {
            const std::string ka = kindLabel(kindOf(a.path, a.directory));
            const std::string kb = kindLabel(kindOf(b.path, b.directory));
            if (ka != kb) {
                return ascending ? ka < kb : kb < ka;
            }
            return byName();
        }
        case 2:
            if (a.size != b.size) {
                return ascending ? a.size < b.size : b.size < a.size;
            }
            return byName();
        case 3:
            if (a.modified != b.modified) {
                return ascending ? a.modified < b.modified : b.modified < a.modified;
            }
            return byName();
        default: return ascending ? byName() : byNameDesc();
        }
    });
}

void AssetsPanel::scanTree(const fs::path& root) {
    std::error_code ec;
    auto build = [&](auto&& self, FolderNode& node, int depth) -> void {
        node.children.clear();
        if (depth > 12) {
            return;
        }
        for (const auto& entry :
             fs::directory_iterator(root / node.relative, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_directory(ec)) {
                continue;
            }
            const std::string name = text::fromPath(entry.path().filename());
            if (name.starts_with(".") || project::isIgnoredFolder(name)) {
                continue;
            }
            FolderNode child;
            child.name = name;
            child.relative = node.relative / entry.path().filename();
            self(self, child, depth + 1);
            node.children.push_back(std::move(child));
        }
        std::sort(node.children.begin(), node.children.end(), [](const FolderNode& a, const FolderNode& b) {
            return text::foldForSearch(a.name) < text::foldForSearch(b.name);
        });
    };
    tree_.relative.clear();
    build(build, tree_, 0);
}

// ---------------------------------------------------------------------------
// Navegação e seleção
// ---------------------------------------------------------------------------
void AssetsPanel::navigate(fs::path folder, bool remember) {
    if (folder == folder_ && filter_.empty()) {
        return;
    }
    if (remember && folder != folder_) {
        back_.push_back(folder_);
        forward_.clear();
    }
    folder_ = std::move(folder);
    filter_.clear();
    selection_.clear();
    anchor_.clear();
    renaming_.clear();
    revealFolder_ = true;
    nextScan_ = 0.0;
}

void AssetsPanel::goBack() {
    if (back_.empty()) {
        return;
    }
    forward_.push_back(folder_);
    fs::path target = std::move(back_.back());
    back_.pop_back();
    navigate(std::move(target), false);
}

void AssetsPanel::goForward() {
    if (forward_.empty()) {
        return;
    }
    back_.push_back(folder_);
    fs::path target = std::move(forward_.back());
    forward_.pop_back();
    navigate(std::move(target), false);
}

bool AssetsPanel::isSelected(const fs::path& path) const {
    return contains(selection_, path);
}

void AssetsPanel::selectOnly(const fs::path& path) {
    selection_ = {path};
    anchor_ = path;
}

std::vector<fs::path> AssetsPanel::dragGroup(const fs::path& dragged) const {
    if (isSelected(dragged)) {
        return selection_;
    }
    return {dragged};
}

fs::path AssetsPanel::currentFolder(Editor& editor) const {
    return editor.projectRoot() / folder_;
}

void AssetsPanel::startRename(const fs::path& path) {
    renaming_ = path;
    renameBuffer_ = text::fromPath(path.filename());
    renameFocus_ = true;
    renameSelect_ = true;
}

void AssetsPanel::revealNew(Frame& frame, const fs::path& path, bool rename) {
    selectOnly(path);
    pendingReveal_ = path;
    if (rename) {
        startRename(path);
    }
    frame.rescan = true;
}

void AssetsPanel::requestDelete(Editor& editor, std::vector<fs::path> paths) {
    if (paths.empty() || !editor.isEditing()) {
        return;
    }
    deleteUsers_.clear();
    const fs::path& root = editor.projectRoot();
    for (const fs::path& path : paths) {
        for (std::string& user : project::findReferences(root, project::relativeAssetPath(root, path))) {
            // Quem também vai para a Lixeira não conta.
            if (!contains(paths, root / text::toPath(user)) &&
                std::find(deleteUsers_.begin(), deleteUsers_.end(), user) == deleteUsers_.end()) {
                deleteUsers_.push_back(std::move(user));
            }
        }
    }
    deleteRequest_ = std::move(paths);
    openDelete_ = true;
}

void AssetsPanel::duplicateSelection(Editor& editor, Frame& frame) {
    std::vector<fs::path> copies;
    for (const fs::path& path : selection_) {
        if (auto copy = editor.duplicateAsset(path)) {
            copies.push_back(*copy);
        }
    }
    if (!copies.empty()) {
        selection_ = copies;
        anchor_ = copies.front();
        pendingReveal_ = copies.front();
        frame.rescan = true;
    }
}

void AssetsPanel::openItem(Editor& editor, Frame& frame, const Item& item) {
    const fs::path& root = frame.root;
    const std::string relative = project::relativeAssetPath(root, item.path);
    switch (kindOf(item.path, item.directory)) {
    case Kind::Folder: frame.navigateTo = fs::relative(item.path, root); break;
    case Kind::Scene:  editor.openScenePath(item.path); break;
    case Kind::Model:
        if (editor.isEditing()) {
            editor.createModelEntity(relative, editor.spawnPoint());
        }
        break;
    case Kind::Prefab:
        if (editor.isEditing()) {
            editor.instantiatePrefabAt(relative, editor.spawnPoint());
        }
        break;
    case Kind::Audio:
        if (editor.isPreviewing(relative)) {
            editor.stopPreview();
        } else {
            editor.previewAudio(relative);
        }
        break;
    case Kind::Script: editor.openCode(item.path); break;
    case Kind::Lut:
        if (editor.isEditing() && editor.scene().environment().grading.lut != relative) {
            editor.execute("Trocar LUT", [&editor, relative] { editor.scene().environment().grading.lut = relative; });
        }
        break;
    default: editor.openInSystem(item.path); break;
    }
}

// ---------------------------------------------------------------------------
// Interação com um item (grade ou lista)
// ---------------------------------------------------------------------------
void AssetsPanel::itemInteraction(Editor& editor, Frame& frame, const Item& item, std::size_t index) {
    const Kind kind = kindOf(item.path, item.directory);
    const fs::path& root = frame.root;
    const ImGuiIO& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    frame.anyItemHovered |= hovered;

    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (!renaming_.empty() && renaming_ != item.path) {
            renaming_.clear();
        }
        if (io.KeyCtrl) {
            if (isSelected(item.path)) {
                std::erase(selection_, item.path);
            } else {
                selection_.push_back(item.path);
            }
            anchor_ = item.path;
        } else if (io.KeyShift && !anchor_.empty()) {
            const auto anchor = std::find_if(items_.begin(), items_.end(),
                                             [&](const Item& other) { return other.path == anchor_; });
            if (anchor != items_.end()) {
                const std::size_t from = static_cast<std::size_t>(anchor - items_.begin());
                selection_.clear();
                for (std::size_t i = std::min(from, index); i <= std::max(from, index); ++i) {
                    selection_.push_back(items_[i].path);
                }
            } else {
                selectOnly(item.path);
            }
        } else if (!isSelected(item.path)) {
            selectOnly(item.path);
        }
    }
    // Clique simples num item de uma seleção maior: ao soltar (sem arrastar), fica só ele.
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !io.KeyCtrl && !io.KeyShift &&
        selection_.size() > 1 && isSelected(item.path)) {
        const float threshold = io.MouseDragThreshold;
        if (io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < threshold * threshold) {
            selectOnly(item.path);
        }
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && renaming_ != item.path) {
        openItem(editor, frame, item);
    }

    // Arrastar: o item (e a seleção, se ele fizer parte dela).
    const std::string relative = project::relativeAssetPath(root, item.path);
    if (renaming_ != item.path && ImGui::BeginDragDropSource()) {
        if (dragging_.empty() || !contains(dragging_, item.path)) {
            dragging_ = dragGroup(item.path);
        }
        ImGui::SetDragDropPayload(payloadFor(kind), relative.c_str(), relative.size() + 1);
        const float icon = ImGui::GetTextLineHeight() * 1.6f;
        drawKindIcon(ImGui::GetWindowDrawList(), kind, ImGui::GetCursorScreenPos() + ImVec2(icon * 0.5f, icon * 0.5f),
                     icon * 0.8f);
        ImGui::Dummy({icon, icon});
        ImGui::SameLine();
        if (dragging_.size() > 1) {
            ImGui::Text("%s  (+%zu)", item.name.c_str(), dragging_.size() - 1);
        } else {
            ImGui::TextUnformatted(item.name.c_str());
        }
        switch (kind) {
        case Kind::Script: ImGui::TextDisabled("Solte numa entidade para anexar, ou numa pasta para mover"); break;
        case Kind::Model:
        case Kind::Prefab:
        case Kind::Audio:  ImGui::TextDisabled("Solte na cena para criar, ou numa pasta para mover"); break;
        case Kind::Scene:  ImGui::TextDisabled("Solte na cena para abrir, ou numa pasta para mover"); break;
        default:           ImGui::TextDisabled("Solte numa pasta para mover"); break;
        }
        ImGui::EndDragDropSource();
    }
    if (item.directory) {
        folderDropTarget(editor, frame, item.path);
    }

    if (hovered && !ImGui::GetDragDropPayload() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(relative.c_str());
        if (kind == Kind::Audio) {
            if (const auto clip = editor.assets().audioClip(relative)) {
                ImGui::TextDisabled("%s", std::format("{:.2f} s · {} · {} Hz · clique duplo para ouvir",
                                                      clip->duration(), clip->channels == 2 ? "estéreo" : "mono",
                                                      clip->sampleRate).c_str());
            }
        } else if (!item.directory) {
            ImGui::TextDisabled("%s · %s · %s", kindLabel(kind), formatSize(item.size).c_str(),
                                formatTime(item.modified).c_str());
        }
        ImGui::EndTooltip();
    }

    if (ImGui::BeginPopupContextItem("##menu")) {
        if (!isSelected(item.path)) {
            selectOnly(item.path);
        }
        itemMenu(editor, frame, item);
        ImGui::EndPopup();
    }
}

void AssetsPanel::itemMenu(Editor& editor, Frame& frame, const Item& item) {
    const Kind kind = kindOf(item.path, item.directory);
    const std::string relative = project::relativeAssetPath(frame.root, item.path);
    const bool editing = editor.isEditing();
    const bool single = selection_.size() <= 1;

    switch (kind) {
    case Kind::Folder:
        if (ImGui::MenuItem("Abrir", "Enter")) {
            frame.navigateTo = fs::relative(item.path, frame.root);
        }
        break;
    case Kind::Scene:
        if (ImGui::MenuItem("Abrir cena", "Enter")) {
            editor.openScenePath(item.path);
        }
        break;
    case Kind::Model:
        if (ImGui::MenuItem("Criar na cena", "Enter", false, editing)) {
            editor.createModelEntity(relative, editor.spawnPoint());
        }
        break;
    case Kind::Prefab:
        if (ImGui::MenuItem("Instanciar na cena", "Enter", false, editing)) {
            editor.instantiatePrefabAt(relative, editor.spawnPoint());
        }
        break;
    case Kind::Audio:
        if (ImGui::MenuItem(editor.isPreviewing(relative) ? "Parar" : "Ouvir", "Enter")) {
            if (editor.isPreviewing(relative)) {
                editor.stopPreview();
            } else {
                editor.previewAudio(relative);
            }
        }
        if (ImGui::MenuItem("Criar som na cena", nullptr, false, editing)) {
            editor.createSoundEntity(relative, editor.spawnPoint());
        }
        break;
    case Kind::Image:
        if (ImGui::MenuItem("Usar como céu da cena", nullptr, false, editing && single)) {
            std::string& sky = editor.scene().environment().skyImage;
            if (sky != relative) {
                editor.execute("Trocar céu", [&] { sky = relative; });
            }
        }
        if (ImGui::MenuItem("Abrir com o programa padrão", "Enter")) {
            editor.openInSystem(item.path);
        }
        break;
    case Kind::Lut:
        if (ImGui::MenuItem("Usar como LUT da cena", "Enter", false, editing && single)) {
            std::string& lut = editor.scene().environment().grading.lut;
            if (lut != relative) {
                editor.execute("Trocar LUT", [&] { lut = relative; });
            }
        }
        if (ImGui::MenuItem("Abrir com o programa padrão")) {
            editor.openInSystem(item.path);
        }
        break;
    case Kind::Script:
        if (ImGui::MenuItem("Editar", "Enter")) {
            editor.openCode(item.path);
        }
        if (ImGui::MenuItem("Abrir com o programa padrão")) {
            editor.openInSystem(item.path);
        }
        break;
    default:
        if (ImGui::MenuItem("Abrir com o programa padrão", "Enter")) {
            editor.openInSystem(item.path);
        }
        break;
    }
    if (kind == Kind::Folder) {
        if (ImGui::MenuItem("Nova pasta dentro", nullptr, false, editing)) {
            if (auto folder = editor.createAssetFolder(item.path)) {
                frame.navigateTo = fs::relative(item.path, frame.root);
                pendingReveal_ = *folder;
                frame.rescan = true;
            }
        }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Renomear", "F2", false, editing && single)) {
        startRename(item.path);
    }
    if (ImGui::MenuItem("Duplicar", "Ctrl+D", false, editing)) {
        duplicateSelection(editor, frame);
    }
    if (ImGui::MenuItem("Mover para a Lixeira", "Del", false, editing)) {
        requestDelete(editor, selection_);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Copiar caminho")) {
        ImGui::SetClipboardText(relative.c_str());
    }
    if (ImGui::MenuItem("Mostrar no Explorer")) {
        editor.revealInSystem(item.path);
    }
    if (!filter_.empty() && ImGui::MenuItem("Abrir a pasta do item")) {
        const fs::path folder = fs::relative(item.path.parent_path(), frame.root);
        frame.navigateTo = folder == "." ? fs::path{} : folder;
        pendingReveal_ = item.path;
        selectOnly(item.path);
    }
}

void AssetsPanel::folderDropTarget(Editor& editor, Frame& frame, const fs::path& folder) {
    if (!ImGui::BeginDragDropTarget()) {
        return;
    }
    for (const char* type : {ui::kAssetPayload, ui::kFolderPayload, ui::kFilePayload}) {
        const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(type, ImGuiDragDropFlags_AcceptBeforeDelivery);
        if (!payload) {
            continue;
        }
        const fs::path dragged = frame.root / text::toPath(static_cast<const char*>(payload->Data));
        std::vector<fs::path> group = contains(dragging_, dragged) ? dragging_ : std::vector<fs::path>{dragged};
        // Uma pasta não entra nela mesma nem numa pasta dentro dela.
        std::erase_if(group, [&](const fs::path& path) {
            return isInside(folder, path) || path.parent_path() == folder;
        });
        if (payload->IsDelivery()) {
            if (!group.empty() && editor.isEditing()) {
                frame.moveSources = std::move(group);
                frame.moveTarget = folder;
            }
            springTarget_.clear();
        } else if (springTarget_ != folder) {
            // Parado sobre a pasta: depois de um instante ela abre (para soltar lá dentro).
            springTarget_ = folder;
            springTime_ = ImGui::GetTime();
        } else if (ImGui::GetTime() - springTime_ > kSpringDelay && !group.empty()) {
            const fs::path relative = fs::relative(folder, frame.root);
            if (relative != folder_) {
                frame.navigateTo = relative == "." ? fs::path{} : relative;
                // Ir para a pasta não apaga o histórico do arrasto.
            }
            springTime_ = ImGui::GetTime() + 1e6;
        }
        break;
    }
    ImGui::EndDragDropTarget();
}

void AssetsPanel::drawRename(Editor& editor, Frame& frame, const Item& item, float width) {
    ImGui::SetNextItemWidth(width);
    if (renameFocus_) {
        ImGui::SetKeyboardFocusHere();
        renameFocus_ = false;
    }
    if (renameSelect_) {
        frame.renameSelection = item.directory ? static_cast<int>(renameBuffer_.size())
                                               : static_cast<int>(text::fromPath(item.path.stem()).size());
        renameSelect_ = false;
    }
    static int selectBytes = -1; // vive entre quadros até a caixa ficar ativa
    if (frame.renameSelection >= 0) {
        selectBytes = frame.renameSelection;
    }
    const bool enter = ImGui::InputText("##nome", &renameBuffer_,
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackAlways |
                                            ImGuiInputTextFlags_AutoSelectAll,
                                        renameCallback, &selectBytes);
    if (enter || ImGui::IsItemDeactivated()) {
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);
        const fs::path path = renaming_;
        renaming_.clear();
        std::string name = renameBuffer_;
        while (!name.empty() && name.back() == ' ') {
            name.pop_back();
        }
        while (!name.empty() && name.front() == ' ') {
            name.erase(name.begin());
        }
        if (!cancel && !name.empty() && name != item.name) {
            if (auto renamed = editor.renameAsset(path, name)) {
                std::replace(selection_.begin(), selection_.end(), path, *renamed);
                anchor_ = *renamed;
                pendingReveal_ = *renamed;
                frame.rescan = true;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Barra de cima: histórico, caminho, busca e ações
// ---------------------------------------------------------------------------
void AssetsPanel::drawNewMenu(Editor& editor, Frame& frame) {
    const bool editing = editor.isEditing();
    const fs::path folder = currentFolder(editor);
    if (ImGui::MenuItem("Pasta", nullptr, false, editing)) {
        if (auto path = editor.createAssetFolder(folder)) {
            revealNew(frame, *path, true);
        }
    }
    if (ImGui::MenuItem("Cena", nullptr, false, editing)) {
        if (auto path = editor.createSceneFile(folder)) {
            revealNew(frame, *path, true);
        }
    }
    if (ImGui::MenuItem("Script Lua", nullptr, false, editing)) {
        if (auto path = editor.createScriptFile(folder)) {
            revealNew(frame, *path, true);
        }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Importar arquivos para esta pasta...", nullptr, false, editing)) {
        editor.importFilesDialog(folder);
    }
    ImGui::SetItemTooltip("Copia arquivos do computador para cá.\nTambém dá para arrastar do Explorer.");
}

void AssetsPanel::drawToolbar(Editor& editor, Frame& frame) {
    const fs::path& root = frame.root;
    const ImGuiStyle& style = ImGui::GetStyle();

    ImGui::BeginDisabled(back_.empty());
    if (ImGui::ArrowButton("##voltar", ImGuiDir_Left)) {
        goBack();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Voltar (Alt+Esquerda)");
    ImGui::SameLine(0, ui::em(0.2f));
    ImGui::BeginDisabled(forward_.empty());
    if (ImGui::ArrowButton("##avancar", ImGuiDir_Right)) {
        goForward();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Avançar (Alt+Direita)");
    ImGui::SameLine(0, ui::em(0.2f));
    ImGui::BeginDisabled(folder_.empty());
    if (ImGui::ArrowButton("##subir", ImGuiDir_Up)) {
        frame.navigateTo = folder_.parent_path();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Pasta de cima (Alt+Cima)");

    // Caminho clicável; cada parte também recebe itens arrastados.
    const auto info = project::open(root);
    const std::string projectName = info ? info->name : text::fromPath(root.filename());
    ImGui::SameLine();
    if (ImGui::SmallButton((projectName + "##raiz").c_str())) {
        frame.navigateTo = fs::path{};
    }
    folderDropTarget(editor, frame, root);
    if (ImGui::IsItemHovered() && !ImGui::GetDragDropPayload()) {
        ImGui::SetTooltip("%s%s", text::fromPath(root).c_str(),
                          info ? "" : "\n(sem projeto.izproject: use Arquivo > Novo projeto)");
    }
    fs::path partial;
    for (const fs::path& part : folder_) {
        partial /= part;
        ImGui::SameLine(0, ui::em(0.2f));
        ImGui::TextDisabled("›");
        ImGui::SameLine(0, ui::em(0.2f));
        const std::string label = text::fromPath(part) + "##" + text::fromPathGeneric(partial);
        if (ImGui::SmallButton(label.c_str())) {
            frame.navigateTo = partial;
        }
        folderDropTarget(editor, frame, root / partial);
    }

    // À direita: busca, novo, vista, atualizar.
    const auto buttonWidth = [&](const char* label) {
        return ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.0f;
    };
    const float searchWidth = ui::em(12.0f);
    const float right = searchWidth + buttonWidth("+ Novo") + buttonWidth("Grade") + buttonWidth("Atualizar") +
                        style.ItemSpacing.x * 3.0f;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + ui::em(1.0f), ImGui::GetWindowContentRegionMax().x - right));
    ImGui::SetNextItemWidth(searchWidth);
    if (ImGui::InputTextWithHint("##filtro", "Buscar no projeto...", &filter_)) {
        nextScan_ = 0.0;
    }
    ImGui::SetItemTooltip("Procura pelo nome em todas as pastas do projeto");
    ImGui::SameLine();
    if (ImGui::Button("+ Novo")) {
        ImGui::OpenPopup("##novo");
    }
    if (ImGui::BeginPopup("##novo")) {
        drawNewMenu(editor, frame);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(listView_ ? "Grade" : "Lista")) {
        listView_ = !listView_;
    }
    ImGui::SetItemTooltip(listView_ ? "Mostrar como grade de ícones" : "Mostrar como lista com detalhes");
    ImGui::SameLine();
    if (ImGui::Button("Atualizar")) {
        editor.assets().refresh();
        frame.rescan = true;
    }
}

// ---------------------------------------------------------------------------
// Árvore de pastas
// ---------------------------------------------------------------------------
void AssetsPanel::drawTree(Editor& editor, Frame& frame, const FolderNode& node, int depth) {
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanAvailWidth;
    if (node.children.empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf;
    }
    if (depth == 0) {
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    }
    if (filter_.empty() && node.relative == folder_) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    if (revealFolder_ && node.relative != folder_ && isInside(folder_, node.relative)) {
        ImGui::SetNextItemOpen(true);
    }
    const std::string id = "##" + text::fromPathGeneric(node.relative);
    const bool open = ImGui::TreeNodeEx(id.c_str(), flags);
    const ImVec2 min = ImGui::GetItemRectMin();
    const float line = ImGui::GetTextLineHeight();
    const float labelX = min.x + ImGui::GetTreeNodeToLabelSpacing();
    const float y = min.y + ImGui::GetStyle().FramePadding.y;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    drawKindIcon(dl, Kind::Folder, {labelX + line * 0.5f, y + line * 0.55f}, line * 0.8f);
    dl->AddText({labelX + line * 1.3f, y}, ImGui::GetColorU32(ImGuiCol_Text), node.name.c_str());

    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
        frame.navigateTo = node.relative;
    }
    const fs::path absolute = frame.root / node.relative;
    if (depth > 0 && ImGui::BeginDragDropSource()) {
        dragging_ = {absolute};
        const std::string relative = text::fromPathGeneric(node.relative);
        ImGui::SetDragDropPayload(ui::kFolderPayload, relative.c_str(), relative.size() + 1);
        ImGui::TextUnformatted(node.name.c_str());
        ImGui::TextDisabled("Solte numa pasta para mover");
        ImGui::EndDragDropSource();
    }
    folderDropTarget(editor, frame, absolute);
    if (ImGui::BeginPopupContextItem("##pasta")) {
        const bool editing = editor.isEditing();
        if (ImGui::MenuItem("Abrir")) {
            frame.navigateTo = node.relative;
        }
        if (ImGui::MenuItem("Nova pasta dentro", nullptr, false, editing)) {
            if (auto folder = editor.createAssetFolder(absolute)) {
                frame.navigateTo = node.relative;
                pendingReveal_ = *folder;
                frame.rescan = true;
            }
        }
        if (depth > 0) {
            if (ImGui::MenuItem("Renomear", "F2", false, editing)) {
                frame.navigateTo = node.relative.parent_path();
                pendingReveal_ = absolute;
                selectOnly(absolute);
                startRename(absolute);
            }
            if (ImGui::MenuItem("Mover para a Lixeira", nullptr, false, editing)) {
                requestDelete(editor, {absolute});
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Mostrar no Explorer")) {
            editor.revealInSystem(absolute);
        }
        ImGui::EndPopup();
    }
    if (open) {
        for (const FolderNode& child : node.children) {
            drawTree(editor, frame, child, depth + 1);
        }
        ImGui::TreePop();
    }
}

// ---------------------------------------------------------------------------
// Itens: grade de ícones
// ---------------------------------------------------------------------------
void AssetsPanel::drawGrid(Editor& editor, Frame& frame) {
    const fs::path& root = frame.root;
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsWindowHovered() && io.KeyCtrl && io.MouseWheel != 0.0f) {
        tileScale_ = std::clamp(tileScale_ * (1.0f + 0.1f * io.MouseWheel), 0.6f, 2.2f);
    }
    const bool searching = !filter_.empty();
    const float line = ImGui::GetTextLineHeight();
    const float tile = ui::em(6.0f) * tileScale_;
    const float tileHeight = tile + (searching ? line : 0.0f);
    const float iconSize = ui::em(2.6f) * tileScale_;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const int columns =
        std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + spacing) / (tile + spacing)));
    ImDrawList* dl = ImGui::GetWindowDrawList();

    for (std::size_t i = 0; i < items_.size(); ++i) {
        const Item& item = items_[i];
        const Kind kind = kindOf(item.path, item.directory);
        const std::string relative = project::relativeAssetPath(root, item.path);
        const bool renaming = renaming_ == item.path;

        ImGui::PushID(relative.c_str());
        if (i % static_cast<std::size_t>(columns) != 0) {
            ImGui::SameLine();
        }
        const ImVec2 start = ImGui::GetCursorScreenPos();
        ImGui::Selectable("##tile", isSelected(item.path),
                          ImGuiSelectableFlags_AllowDoubleClick | (renaming ? ImGuiSelectableFlags_AllowOverlap : 0),
                          {tile, tileHeight});
        itemInteraction(editor, frame, item, i);
        if (pendingReveal_ == item.path) {
            ImGui::SetScrollHereY(0.5f);
            pendingReveal_.clear();
        }

        drawKindIcon(dl, kind, {start.x + tile * 0.5f, start.y + tile * 0.42f}, iconSize);
        if (kind == Kind::Audio && editor.isPreviewing(relative)) {
            // Tocando agora: moldura na cor de destaque e um "play" no canto.
            dl->AddRect(start, {start.x + tile, start.y + tileHeight}, ui::color(theme::kAccent), ui::em(0.3f), 0,
                        ui::em(0.1f));
            ui::drawIcon(dl, ui::Icon::Play, {start.x + tile - ui::em(0.8f), start.y + ui::em(0.8f)}, ui::em(0.45f),
                         ui::color(theme::kAccent));
        }
        const float labelY = start.y + tile * 0.82f;
        if (renaming) {
            const ImVec2 after = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos({start.x, labelY - ImGui::GetStyle().FramePadding.y});
            drawRename(editor, frame, item, tile);
            // Volta o layout para depois da peça (o próximo SameLine se apoia nela).
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({tile, tileHeight});
            (void)after;
        } else {
            const std::string label = fitText(displayName(item.path, kind), tile - ui::em(0.3f));
            const float textWidth = ImGui::CalcTextSize(label.c_str()).x;
            dl->AddText({start.x + (tile - textWidth) * 0.5f, labelY}, ImGui::GetColorU32(ImGuiCol_Text),
                        label.c_str());
        }
        if (searching) {
            const std::string where = fitText(item.location.empty() ? "(raiz)" : item.location, tile - ui::em(0.3f));
            const float width = ImGui::CalcTextSize(where.c_str()).x;
            dl->AddText({start.x + (tile - width) * 0.5f, labelY + line}, ImGui::GetColorU32(ImGuiCol_TextDisabled),
                        where.c_str());
        }
        ImGui::PopID();
    }
}

// ---------------------------------------------------------------------------
// Itens: lista com detalhes (ordenável)
// ---------------------------------------------------------------------------
void AssetsPanel::drawList(Editor& editor, Frame& frame) {
    const fs::path& root = frame.root;
    const bool searching = !filter_.empty();
    const int columns = searching ? 5 : 4;
    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable(searching ? "##busca" : "##lista", columns, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Nome", ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_WidthStretch, 3.0f, 0);
    ImGui::TableSetupColumn("Tipo", ImGuiTableColumnFlags_WidthStretch, 1.2f, 1);
    ImGui::TableSetupColumn("Tamanho", ImGuiTableColumnFlags_WidthStretch, 1.0f, 2);
    ImGui::TableSetupColumn("Modificado", ImGuiTableColumnFlags_WidthStretch, 1.5f, 3);
    if (searching) {
        ImGui::TableSetupColumn("Pasta", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 1.5f, 4);
    }
    ImGui::TableHeadersRow();
    if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsDirty) {
        if (specs->SpecsCount > 0) {
            sortColumn_ = static_cast<int>(specs->Specs[0].ColumnUserID);
            sortAscending_ = specs->Specs[0].SortDirection != ImGuiSortDirection_Descending;
            sortItems();
        }
        specs->SpecsDirty = false;
    }

    const float line = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const Item& item = items_[i];
        const Kind kind = kindOf(item.path, item.directory);
        const std::string relative = project::relativeAssetPath(root, item.path);
        const bool renaming = renaming_ == item.path;
        ImGui::PushID(relative.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        ImGui::Selectable("##linha", isSelected(item.path),
                          ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick |
                              (renaming ? ImGuiSelectableFlags_AllowOverlap : 0),
                          {0.0f, line});
        itemInteraction(editor, frame, item, i);
        if (pendingReveal_ == item.path) {
            ImGui::SetScrollHereY(0.5f);
            pendingReveal_.clear();
        }
        drawKindIcon(dl, kind, {start.x + line * 0.5f, start.y + line * 0.5f}, line * 0.8f);
        const float textX = start.x + line * 1.4f;
        if (renaming) {
            ImGui::SameLine();
            ImGui::SetCursorScreenPos({textX, start.y - ImGui::GetStyle().FramePadding.y});
            drawRename(editor, frame, item, ImGui::GetContentRegionMax().x - (textX - ImGui::GetWindowPos().x));
        } else {
            dl->AddText({textX, start.y}, ImGui::GetColorU32(ImGuiCol_Text), item.name.c_str());
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(kindLabel(kind));
        ImGui::TableNextColumn();
        if (!item.directory) {
            ImGui::TextUnformatted(formatSize(item.size).c_str());
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(formatTime(item.modified).c_str());
        if (searching) {
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", item.location.empty() ? "(raiz)" : item.location.c_str());
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

// ---------------------------------------------------------------------------
// Rodapé
// ---------------------------------------------------------------------------
void AssetsPanel::drawStatus(Editor& editor) {
    (void)editor;
    std::string status = filter_.empty() ? std::format("{} itens", items_.size())
                                         : std::format("{} encontrados no projeto", items_.size());
    if (selection_.size() == 1) {
        const auto found = std::find_if(items_.begin(), items_.end(),
                                        [&](const Item& item) { return item.path == selection_.front(); });
        if (found != items_.end()) {
            status += "   ·   " + found->name;
            if (!found->directory) {
                status += "   ·   " + formatSize(found->size);
            }
            if (const std::string time = formatTime(found->modified); !time.empty()) {
                status += "   ·   " + time;
            }
        }
    } else if (selection_.size() > 1) {
        std::uintmax_t total = 0;
        for (const Item& item : items_) {
            if (!item.directory && isSelected(item.path)) {
                total += item.size;
            }
        }
        status += std::format("   ·   {} selecionados   ·   {}", selection_.size(), formatSize(total));
    }
    ImGui::TextDisabled("%s", status.c_str());
    if (!listView_) {
        const float width = ui::em(7.0f);
        ImGui::SameLine(std::max(ImGui::GetCursorPosX() + ui::em(1.0f), ImGui::GetWindowContentRegionMax().x - width));
        ImGui::SetNextItemWidth(width);
        ImGui::SliderFloat("##tamanho", &tileScale_, 0.6f, 2.2f, "");
        ImGui::SetItemTooltip("Tamanho dos ícones (Ctrl + roda do mouse)");
    }
}

// ---------------------------------------------------------------------------
// Teclado (com o painel em foco)
// ---------------------------------------------------------------------------
void AssetsPanel::handleKeys(Editor& editor, Frame& frame) {
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        return;
    }
    // Navegação funciona até digitando na busca; o resto, não.
    if (ImGui::Shortcut(ImGuiMod_Alt | ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_MouseX1)) {
        goBack();
    }
    if (ImGui::Shortcut(ImGuiMod_Alt | ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_MouseX2)) {
        goForward();
    }
    if (ImGui::Shortcut(ImGuiMod_Alt | ImGuiKey_UpArrow) && !folder_.empty()) {
        frame.navigateTo = folder_.parent_path();
    }
    if (ImGui::GetIO().WantTextInput || !renaming_.empty()) {
        return;
    }
    if (ImGui::Shortcut(ImGuiKey_Backspace)) {
        goBack();
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_A)) {
        selection_.clear();
        for (const Item& item : items_) {
            selection_.push_back(item.path);
        }
    }
    if (ImGui::Shortcut(ImGuiKey_Escape)) {
        selection_.clear();
    }
    if (selection_.empty()) {
        return;
    }
    if (ImGui::Shortcut(ImGuiKey_F2) && selection_.size() == 1 && editor.isEditing()) {
        startRename(selection_.front());
        pendingReveal_ = selection_.front();
    }
    if (ImGui::Shortcut(ImGuiKey_Delete)) {
        requestDelete(editor, selection_);
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D) && editor.isEditing()) {
        duplicateSelection(editor, frame);
    }
    if ((ImGui::Shortcut(ImGuiKey_Enter) || ImGui::Shortcut(ImGuiKey_KeypadEnter)) && selection_.size() == 1) {
        const auto found = std::find_if(items_.begin(), items_.end(),
                                        [&](const Item& item) { return item.path == selection_.front(); });
        if (found != items_.end()) {
            const Item item = *found; // openItem pode pedir nova leitura
            openItem(editor, frame, item);
        }
    }
}

void AssetsPanel::drawDeleteModal(Editor& editor, Frame& frame) {
    if (std::exchange(openDelete_, false)) {
        ImGui::OpenPopup(kDeletePopup);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(kDeletePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const fs::path& root = frame.root;
    if (deleteRequest_.size() == 1) {
        ImGui::Text("Mover \"%s\" para a Lixeira?", text::fromPath(deleteRequest_.front().filename()).c_str());
    } else {
        ImGui::Text("Mover %zu itens para a Lixeira?", deleteRequest_.size());
        for (std::size_t i = 0; i < deleteRequest_.size() && i < 8; ++i) {
            ImGui::BulletText("%s", project::relativeAssetPath(root, deleteRequest_[i]).c_str());
        }
        if (deleteRequest_.size() > 8) {
            ImGui::TextDisabled("e mais %zu", deleteRequest_.size() - 8);
        }
    }
    if (!deleteUsers_.empty()) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kWarning);
        ImGui::TextUnformatted("Ainda em uso por:");
        ImGui::PopStyleColor();
        for (std::size_t i = 0; i < deleteUsers_.size() && i < 8; ++i) {
            ImGui::BulletText("%s", deleteUsers_[i].c_str());
        }
        if (deleteUsers_.size() > 8) {
            ImGui::TextDisabled("e mais %zu", deleteUsers_.size() - 8);
        }
        ImGui::TextDisabled("Essas referências vão ficar quebradas.");
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Dá para restaurar pela Lixeira do Windows.");
    ImGui::Spacing();
    const float width = ui::em(9.0f);
    if (ImGui::Button("Mover para a Lixeira", {width, 0}) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) {
        editor.trashAssets(deleteRequest_);
        for (const fs::path& path : deleteRequest_) {
            std::erase(selection_, path);
            // Apagou a pasta onde estamos (ou uma de cima): volta para a raiz.
            if (!folder_.empty() && isInside(root / folder_, path)) {
                frame.navigateTo = fs::path{};
            }
        }
        deleteRequest_.clear();
        frame.rescan = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancelar", {width, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        deleteRequest_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ---------------------------------------------------------------------------
// Painel
// ---------------------------------------------------------------------------
void AssetsPanel::draw(Editor& editor, bool* open) {
    if (!ImGui::Begin(window::kAssets, open)) {
        ImGui::End();
        return;
    }
    Frame frame;
    frame.root = editor.projectRoot();
    const fs::path& root = frame.root;
    if (root != lastRoot_) {
        lastRoot_ = root;
        folder_.clear();
        back_.clear();
        forward_.clear();
        selection_.clear();
        renaming_.clear();
        nextScan_ = 0.0;
    }
    std::error_code ec;
    while (!folder_.empty() && !fs::is_directory(root / folder_, ec)) {
        folder_ = folder_.parent_path(); // a pasta sumiu: fica na de cima que existe
        nextScan_ = 0.0;
    }
    if (!ImGui::GetDragDropPayload()) {
        dragging_.clear();
        springTarget_.clear();
    }
    const double now = ImGui::GetTime();
    if (now >= nextScan_ || filter_ != scannedFilter_) {
        scan(root);
        scanTree(root);
        nextScan_ = now + 2.0; // pega arquivos novos sem pesar
    }

    // Arquivos soltos do Explorer sobre o painel: copiados para a pasta aberta.
    const ImVec2 windowMin = ImGui::GetWindowPos();
    const ImVec2 windowMax = windowMin + ImGui::GetWindowSize();
    if (auto drops = editor.takeDropsInside(windowMin.x, windowMin.y, windowMax.x, windowMax.y); !drops.empty()) {
        std::vector<fs::path> sources;
        for (const Editor::Drop& drop : drops) {
            sources.push_back(drop.path);
        }
        const std::vector<fs::path> imported = editor.importFiles(sources, currentFolder(editor));
        if (!imported.empty()) {
            filter_.clear();
            selection_ = imported;
            anchor_ = imported.front();
            pendingReveal_ = imported.front();
            frame.rescan = true;
        }
    }

    drawToolbar(editor, frame);
    ImGui::Separator();

    const float statusHeight = ImGui::GetFrameHeightWithSpacing();
    const float bodyHeight = std::max(ImGui::GetContentRegionAvail().y - statusHeight, ui::em(3.0f));
    if (ImGui::BeginTable("##corpo", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("pastas", ImGuiTableColumnFlags_WidthFixed, ui::em(11.0f));
        ImGui::TableSetupColumn("itens", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow();

        ImGui::TableNextColumn();
        ImGui::BeginChild("##arvore", {0.0f, bodyHeight});
        tree_.name = project::open(root) ? project::open(root)->name : text::fromPath(root.filename());
        drawTree(editor, frame, tree_, 0);
        revealFolder_ = false;
        ImGui::EndChild();

        ImGui::TableNextColumn();
        const ImGuiWindowFlags itemFlags = ImGui::GetIO().KeyCtrl ? ImGuiWindowFlags_NoScrollWithMouse : 0;
        ImGui::BeginChild("##itens", {0.0f, bodyHeight}, ImGuiChildFlags_None, itemFlags);
        if (listView_) {
            drawList(editor, frame);
        } else {
            drawGrid(editor, frame);
        }
        if (items_.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", filter_.empty()
                                          ? "Pasta vazia. Arraste arquivos do Explorer para cá ou use \"+ Novo\"."
                                          : "Nada encontrado.");
        }
        // Clique no vazio limpa a seleção; botão direito no vazio abre o menu da pasta.
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !frame.anyItemHovered &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyCtrl && !ImGui::IsAnyItemHovered()) {
            selection_.clear();
            renaming_.clear();
        }
        if (ImGui::BeginPopupContextWindow("##vazio", ImGuiPopupFlags_MouseButtonRight |
                                                           ImGuiPopupFlags_NoOpenOverItems)) {
            ImGui::TextDisabled("Novo");
            drawNewMenu(editor, frame);
            ImGui::Separator();
            if (ImGui::MenuItem("Colar caminho da pasta")) {
                ImGui::SetClipboardText(folder_.empty() ? "" : text::fromPathGeneric(folder_).c_str());
            }
            if (ImGui::MenuItem("Mostrar no Explorer")) {
                editor.openInSystem(currentFolder(editor));
            }
            if (ImGui::MenuItem("Atualizar")) {
                editor.assets().refresh();
                frame.rescan = true;
            }
            ImGui::EndPopup();
        }
        ImGui::EndChild();
        ImGui::EndTable();
    }
    drawStatus(editor);
    handleKeys(editor, frame);
    drawDeleteModal(editor, frame);
    ImGui::End();

    // Ações adiadas (mudam a lista que acabou de ser desenhada).
    if (!frame.moveSources.empty()) {
        const std::vector<fs::path> moved = editor.moveAssets(frame.moveSources, frame.moveTarget);
        if (!moved.empty()) {
            selection_ = moved;
            anchor_ = moved.front();
        }
        dragging_.clear();
        frame.rescan = true;
    }
    if (frame.navigateTo) {
        const fs::path target = *frame.navigateTo;
        const auto keep = selection_;
        const fs::path reveal = pendingReveal_;
        navigate(target);
        if (!reveal.empty()) {
            selection_ = keep;
            pendingReveal_ = reveal;
        }
    }
    if (frame.rescan) {
        nextScan_ = 0.0;
    }
}

} // namespace izi::editor
