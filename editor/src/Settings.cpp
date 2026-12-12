#include "Settings.h"

#include <izi/core/Log.h>
#include <izi/scene/SceneSerializer.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace izi::editor {

namespace {

using json = nlohmann::json;

std::filesystem::path fromUtf8(const std::string& text) {
    return std::filesystem::path(reinterpret_cast<const char8_t*>(text.c_str()));
}

std::string toUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

void addRecent(std::vector<std::filesystem::path>& list, const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path normal = std::filesystem::weakly_canonical(path, ec);
    if (ec) {
        normal = path;
    }
    std::erase(list, normal);
    list.insert(list.begin(), normal);
    if (list.size() > EditorSettings::kMaxRecent) {
        list.resize(EditorSettings::kMaxRecent);
    }
}

template <class T>
void read(const json& j, const char* key, T& value) {
    if (const auto it = j.find(key); it != j.end()) {
        try {
            value = it->get<T>();
        } catch (const json::exception&) {
            // valor de tipo errado: mantém o padrão
        }
    }
}

} // namespace

std::filesystem::path EditorSettings::filePath() {
    std::filesystem::path path;
    if (char* prefPath = SDL_GetPrefPath("IziEngine", "Editor")) {
        path = fromUtf8(prefPath) / "preferencias.json";
        SDL_free(prefPath);
    }
    return path;
}

EditorSettings EditorSettings::load() {
    EditorSettings settings;
    const std::filesystem::path path = filePath();
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return settings;
    }
    const auto text = SceneSerializer::loadText(path);
    if (!text) {
        return settings;
    }
    const json j = json::parse(*text, nullptr, false);
    if (!j.is_object()) {
        log::warn("Preferências inválidas em {}; usando o padrão.", path.string());
        return settings;
    }
    std::vector<std::string> scenes;
    std::vector<std::string> projects;
    read(j, "recentScenes", scenes);
    read(j, "recentProjects", projects);
    for (const std::string& s : scenes) {
        settings.recentScenes.push_back(fromUtf8(s));
    }
    for (const std::string& p : projects) {
        settings.recentProjects.push_back(fromUtf8(p));
    }
    read(j, "reopenLastScene", settings.reopenLastScene);
    read(j, "showGrid", settings.showGrid);
    read(j, "showColliders", settings.showColliders);
    read(j, "volume", settings.volume);
    read(j, "muted", settings.muted);
    read(j, "snap", settings.snap);
    read(j, "snapMove", settings.snapMove);
    read(j, "snapRotate", settings.snapRotate);
    read(j, "snapScale", settings.snapScale);
    read(j, "internalCodeEditor", settings.internalCodeEditor);
    read(j, "codeFontSize", settings.codeFontSize);
    // Arquivo editado à mão: números fora da faixa dos controles do editor voltam para dentro.
    const auto keep = [](float& value, float low, float high, float fallback) {
        value = std::isfinite(value) ? std::clamp(value, low, high) : fallback;
    };
    const EditorSettings defaults;
    keep(settings.snapMove, 0.05f, 10.0f, defaults.snapMove);
    keep(settings.snapRotate, 1.0f, 90.0f, defaults.snapRotate);
    keep(settings.snapScale, 0.01f, 5.0f, defaults.snapScale);
    keep(settings.codeFontSize, 10.0f, 32.0f, defaults.codeFontSize);
    keep(settings.volume, 0.0f, 1.0f, defaults.volume);
    read(j, "gameplayWindows", settings.gameplayWindows);
    std::vector<std::string> scripts;
    read(j, "openScripts", scripts);
    for (const std::string& s : scripts) {
        settings.openScripts.push_back(fromUtf8(s));
    }
    return settings;
}

void EditorSettings::save() const {
    const std::filesystem::path path = filePath();
    if (path.empty()) {
        return;
    }
    json j;
    j["recentScenes"] = json::array();
    for (const auto& p : recentScenes) {
        j["recentScenes"].push_back(toUtf8(p));
    }
    j["recentProjects"] = json::array();
    for (const auto& p : recentProjects) {
        j["recentProjects"].push_back(toUtf8(p));
    }
    j["reopenLastScene"] = reopenLastScene;
    j["showGrid"] = showGrid;
    j["showColliders"] = showColliders;
    j["volume"] = volume;
    j["muted"] = muted;
    j["snap"] = snap;
    j["snapMove"] = snapMove;
    j["snapRotate"] = snapRotate;
    j["snapScale"] = snapScale;
    j["internalCodeEditor"] = internalCodeEditor;
    j["codeFontSize"] = codeFontSize;
    j["gameplayWindows"] = gameplayWindows;
    j["openScripts"] = json::array();
    for (const auto& p : openScripts) {
        j["openScripts"].push_back(toUtf8(p));
    }
    std::string error;
    if (!SceneSerializer::saveText(j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace), path, &error)) {
        log::warn("Não foi possível salvar as preferências: {}", error);
    }
}

void EditorSettings::addRecentScene(const std::filesystem::path& path) {
    addRecent(recentScenes, path);
}

void EditorSettings::addRecentProject(const std::filesystem::path& path) {
    addRecent(recentProjects, path);
}

} // namespace izi::editor
