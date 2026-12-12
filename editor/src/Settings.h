#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace izi::editor {

// Preferências do editor, salvas em ~/.local/share/IziEngine/Editor/preferencias.json.
// Campos desconhecidos são ignorados e os ausentes usam o padrão, como nas cenas.
struct EditorSettings {
    static constexpr std::size_t kMaxRecent = 10;

    // Mais recente primeiro; caminhos absolutos.
    std::vector<std::filesystem::path> recentScenes;
    std::vector<std::filesystem::path> recentProjects;

    bool reopenLastScene = true; // ao abrir o editor sem argumentos
    bool showGrid = true;        // grade do chão (z = 0) no viewport
    bool showColliders = false;  // contorno de todos os colisores 2D

    // Ferramentas
    bool snap = false;
    float snapMove = 0.5f;    // metros
    float snapRotate = 15.0f; // graus
    float snapScale = 0.25f;

    // Editor de código
    bool internalCodeEditor = true; // scripts abrem no painel "Código" (senão, no programa do sistema)
    float codeFontSize = 15.0f;
    std::vector<std::filesystem::path> openScripts; // abas abertas, reabertas ao iniciar

    // Janelas de gameplay abertas (títulos), reabertas ao iniciar; o lugar no docking fica
    // no imgui.ini junto com o resto do layout.
    std::vector<std::string> gameplayWindows;

    // Som do editor (prévia e modo de jogo)
    float volume = 0.8f;
    bool muted = false;

    static std::filesystem::path filePath();
    static EditorSettings load();
    void save() const;

    void addRecentScene(const std::filesystem::path& path);
    void addRecentProject(const std::filesystem::path& path);
};

} // namespace izi::editor
