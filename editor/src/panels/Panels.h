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
#include <optional>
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

// Arquivos do projeto: árvore de pastas, navegação com histórico, busca no projeto
// inteiro, grade ou lista, seleção múltipla, renomear, mover arrastando, duplicar,
// Lixeira e arquivos soltos do Explorer.
class AssetsPanel {
public:
    void draw(Editor& editor, bool* open);

private:
    struct Item {
        std::filesystem::path path; // absoluto
        std::string name;
        std::string location;       // pasta relativa (busca no projeto inteiro)
        bool directory = false;
        std::uintmax_t size = 0;
        std::filesystem::file_time_type modified{};
    };
    struct FolderNode {
        std::string name;
        std::filesystem::path relative;
        std::vector<FolderNode> children;
    };
    struct Frame; // estado de um desenho (ações adiadas para depois do laço)

    void scan(const std::filesystem::path& root);
    void scanTree(const std::filesystem::path& root);
    void sortItems();
    void navigate(std::filesystem::path folder, bool remember = true);
    void goBack();
    void goForward();
    void drawToolbar(Editor& editor, Frame& frame);
    void drawNewMenu(Editor& editor, Frame& frame);
    void drawTree(Editor& editor, Frame& frame, const FolderNode& node, int depth);
    void drawGrid(Editor& editor, Frame& frame);
    void drawList(Editor& editor, Frame& frame);
    void drawStatus(Editor& editor);
    void itemInteraction(Editor& editor, Frame& frame, const Item& item, std::size_t index);
    void itemMenu(Editor& editor, Frame& frame, const Item& item);
    void folderDropTarget(Editor& editor, Frame& frame, const std::filesystem::path& folder);
    void drawRename(Editor& editor, Frame& frame, const Item& item, float width);
    void startRename(const std::filesystem::path& path);
    void handleKeys(Editor& editor, Frame& frame);
    void requestDelete(Editor& editor, std::vector<std::filesystem::path> paths);
    void drawDeleteModal(Editor& editor, Frame& frame);
    void openItem(Editor& editor, Frame& frame, const Item& item);
    void duplicateSelection(Editor& editor, Frame& frame);
    void revealNew(Frame& frame, const std::filesystem::path& path, bool rename);
    std::vector<std::filesystem::path> dragGroup(const std::filesystem::path& dragged) const;
    bool isSelected(const std::filesystem::path& path) const;
    void selectOnly(const std::filesystem::path& path);
    std::filesystem::path currentFolder(Editor& editor) const;

    std::filesystem::path folder_; // relativo à raiz do projeto
    std::vector<std::filesystem::path> back_;
    std::vector<std::filesystem::path> forward_;
    std::filesystem::path lastRoot_;
    std::string filter_;
    std::string scannedFilter_;
    double nextScan_ = 0.0;
    std::vector<Item> items_;
    FolderNode tree_;
    bool revealFolder_ = true; // abre a árvore até a pasta atual

    std::vector<std::filesystem::path> selection_;
    std::filesystem::path anchor_; // início de uma seleção com Shift
    std::vector<std::filesystem::path> dragging_; // itens que acompanham o arrasto
    std::filesystem::path springTarget_;          // pasta sob o arrasto (abre depois de um tempo)
    double springTime_ = 0.0;

    std::filesystem::path renaming_;
    std::string renameBuffer_;
    bool renameFocus_ = false;
    bool renameSelect_ = false; // seleciona só o nome (sem a extensão) ao começar
    std::filesystem::path pendingReveal_; // item novo: rolar até ele

    std::vector<std::filesystem::path> deleteRequest_;
    std::vector<std::string> deleteUsers_;
    bool openDelete_ = false;

    bool listView_ = false;
    float tileScale_ = 1.0f;
    int sortColumn_ = 0; // 0 nome, 1 tipo, 2 tamanho, 3 modificado
    bool sortAscending_ = true;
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
    // `pivot`: centro do objeto selecionado (o botão direito gira em volta dele).
    void handleCameraInput(const ImVec2& origin, const ImVec2& size, bool hovered, bool keyboard,
                           const std::optional<glm::vec3>& pivot);
    // Caixa do objeto selecionado no mundo (vazia sem seleção).
    Aabb selectionBounds(Editor& editor) const;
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
    float speedHintTime_ = 0.0f;
    std::optional<glm::vec3> orbitPivot_; // fixado ao começar a girar // mostra a velocidade do voo por um instante depois de mudar
};

} // namespace izi::editor
