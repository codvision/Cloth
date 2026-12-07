#pragma once

#include "EditorCamera.h"

#include <izi/core/UUID.h>
#include <izi/geometry/Aabb.h>
#include <izi/render/RenderTarget.h>

#include <entt/entity/entity.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct ImFont;
struct SDL_GPUCommandBuffer;

namespace izi {
class RenderDevice;
class SceneRenderer;
} // namespace izi

namespace izi::editor {

class Editor;

// Nomes das janelas (também usados para montar o layout padrão).
namespace window {
inline constexpr const char* kViewport = "Cena";
inline constexpr const char* kHierarchy = "Hierarquia";
inline constexpr const char* kInspector = "Inspetor";
inline constexpr const char* kEnvironment = "Ambiente";
inline constexpr const char* kConsole = "Console";
inline constexpr const char* kAssets = "Assets";
} // namespace window

// Lista de entidades agrupadas por camada de profundidade.
class HierarchyPanel {
public:
    void draw(Editor& editor, bool* open);

private:
    struct Frame; // estado de um desenho (filhos por pai, ações adiadas)
    void drawNode(Frame& frame, entt::entity handle);
    void drawRow(Frame& frame, entt::entity handle, bool hasChildren, bool& expanded);

    std::string filter_;
    UUID revealed_ = UUID::null(); // última seleção cujos ancestrais foram abertos
};

// Propriedades e componentes da entidade selecionada.
class InspectorPanel {
public:
    void draw(Editor& editor, bool* open);
};

// Iluminação, névoa e configurações da cena.
class EnvironmentPanel {
public:
    void draw(Editor& editor, bool* open);
};

// Arquivos do projeto: navegar, abrir cenas, arrastar modelos para a cena.
class AssetsPanel {
public:
    void draw(Editor& editor, bool* open);

private:
    std::filesystem::path folder_; // relativo à raiz do projeto
    std::filesystem::path lastRoot_;
    std::string filter_;
    double nextScan_ = 0.0;
    struct Item {
        std::filesystem::path path;
        std::string name;
        bool directory;
    };
    std::vector<Item> items_;
    void scan(const std::filesystem::path& root);
};

// Mensagens do log, com filtros.
class ConsolePanel {
public:
    void draw(Editor& editor, bool* open, ImFont* monospace);

private:
    bool showTrace_ = false;
    bool showInfo_ = true;
    bool showWarn_ = true;
    bool showError_ = true;
    bool autoScroll_ = true;
    std::string filter_;
};

// Vista 3D da cena: câmera livre, seleção por clique, gizmos e modo de jogo.
class ViewportPanel {
public:
    ViewportPanel(RenderDevice& device, SceneRenderer& renderer);

    void prepare(); // antes da interface: aplica redimensionamento pendente
    void draw(Editor& editor);
    void render(SDL_GPUCommandBuffer* commandBuffer, Editor& editor);

    bool isFocused() const { return focused_; }
    void requestWindowFocus() { focusWindow_ = true; }
    EditorCamera& camera() { return camera_; }

private:
    struct Ray {
        glm::vec3 origin;
        glm::vec3 direction;
    };
    Ray mouseRay(const ImVec2& mouse, const ImVec2& origin, const ImVec2& size) const;
    Aabb localBounds(Editor& editor, const std::string& mesh) const;
    void dropAsset(Editor& editor, const std::string& path, const ImVec2& mouse,
                   const ImVec2& origin, const ImVec2& size);
    void handleCameraInput(const ImVec2& origin, const ImVec2& size, bool hovered, bool keyboard);
    bool drawGizmo(Editor& editor, const ImVec2& origin, const ImVec2& size);
    void pick(Editor& editor, const ImVec2& mouse, const ImVec2& origin, const ImVec2& size);
    void drawOverlay(Editor& editor, const ImVec2& origin, const ImVec2& size);
    // Ícones de entidades sem malha visível (luzes, câmeras, grupos) e o alcance da luz
    // selecionada. Os ícones também podem ser clicados para selecionar.
    void drawSceneIcons(Editor& editor, const ImVec2& origin, const ImVec2& size);
    // Grade de 1 m (com linhas fortes a cada 5 m) no chão (z = 0), só na área visível.
    void drawGrid(Editor& editor, const ImVec2& origin, const ImVec2& size);
    struct IconHit {
        entt::entity handle;
        ImVec2 center;
    };
    std::vector<IconHit> iconHits_;
    void focusOnSelection(Editor& editor);

    SceneRenderer& renderer_;
    RenderTarget target_;
    EditorCamera camera_;
    glm::uvec2 desiredSize_{1280, 720};
    bool focused_ = false;
    bool focusWindow_ = false;
    bool gizmoWasUsing_ = false;
    std::uint64_t framedGeneration_ = 0;
    enum class Drag { None, Orbit, Look, Pan } drag_ = Drag::None;
    float speedHintTime_ = 0.0f; // mostra a velocidade do voo por um instante depois de mudar
};

} // namespace izi::editor
