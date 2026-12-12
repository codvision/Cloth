#pragma once

#include "EditorCamera.h"
#include "gameplay/GameplayModel.h"

#include <izi/core/Profiler.h>
#include <izi/core/UUID.h>
#include <izi/geometry/Aabb.h>
#include <izi/render/RenderTarget.h>
#include <izi/script/CodeDocument.h>
#include <izi/script/LuaSyntax.h>

#include <entt/entity/entity.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <imgui.h>

#include <array>
#include <cstdint>
#include <string_view>
#include <utility>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct ImFont;
struct SDL_GPUCommandBuffer;

namespace izi {
struct AnimationGraph;
struct AnimatorComponent;
struct AnimatorStateComponent;
struct CameraFraming;
struct GpuModel;
class Input;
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
inline constexpr const char* kCode = "Código";
inline constexpr const char* kControls = "Controles do jogo";
inline constexpr const char* kAnimation = "Animação";
inline constexpr const char* kProfiler = "Profiler";
} // namespace window

// Partes do inspetor reaproveitadas pelas janelas de gameplay (mesmos widgets, com desfazer).
namespace inspector {
// Desenha o editor detalhado de um componente (chave do arquivo: "characterController"...).
// false se a entidade não tem o componente.
bool drawComponent(Editor& editor, Entity entity, std::string_view key);
// Combo com as ações do mapa de controles do projeto.
void actionProperty(Editor& editor, const char* label, std::string& value);
void framingProperties(Editor& editor, CameraFraming& framing, bool follow, const char* undoLabel);
} // namespace inspector

// Itens de criação de Actors (menus Entidade > Gameplay, "+ Criar", Hierarquia).
void gameplayCreateMenu(Editor& editor);
// Itens "Abrir no Editor de ..." do menu de contexto da hierarquia (só para Actors).
void gameplayContextItems(Editor& editor, Entity entity);

// As seis janelas de gameplay (Actors, Editor de Actor, Editor de Character, Editor de
// PlayerCharacter, Controllers e Jogo/GameMode). Guardam só UUIDs: tudo é procurado na
// cena a cada quadro, então apagar, trocar de cena ou desfazer nunca deixa referência solta.
class GameplayWindows {
public:
    GameplayWindows();
    ~GameplayWindows();
    GameplayWindows(const GameplayWindows&) = delete;
    GameplayWindows& operator=(const GameplayWindows&) = delete;

    void draw(Editor& editor, const Input& input);
    void windowMenuItems();                   // Janela > Gameplay
    bool consumeControlsRequest() { return std::exchange(controlsRequested_, false); }
    bool isOpen(gameplay::Window window) const { return open_[static_cast<std::size_t>(window)]; }

    struct State; // estado de cada janela (filtros, alvos fixados, abas)

private:
    void drawActorManager(Editor& editor);
    void drawActorEditor(Editor& editor);
    void drawCharacterEditor(Editor& editor);
    void drawPlayerEditor(Editor& editor, const Input& input);
    void drawControllerEditor(Editor& editor, const Input& input);
    void drawGameMode(Editor& editor);
    void syncSettings(Editor& editor);

    std::array<bool, gameplay::kWindowCount> open_{};
    std::array<bool, gameplay::kWindowCount> savedOpen_{};
    std::array<int, gameplay::kWindowCount> requestedTab_{};
    bool loaded_ = false;
    bool controlsRequested_ = false;
    std::uint64_t generation_ = 0;
    std::unique_ptr<State> state_;
};

// Tempo de CPU por zona, etapas da GPU, histórico de quadros e capturas para o Perfetto.
class ProfilerPanel {
public:
    void draw(Editor& editor, SceneRenderer& renderer, bool* open);

private:
    void drawHistory(const std::deque<profiler::Frame>& frames, std::size_t current);
    void drawTimeline(const profiler::Frame& frame);
    void drawZoneTable(const std::vector<profiler::ZoneSummary>& zones, double totalMs);
    void drawGpu(const std::deque<profiler::Frame>& frames, const profiler::Frame& frame, bool measuring);

    std::optional<std::size_t> selected_; // índice no histórico (só com o profiler pausado)
    bool average_ = true;
    std::filesystem::path lastCapture_;
};

// Ações do jogo (pular, atacar...) e as teclas e botões de cada uma.
class ControlsPanel {
public:
    void draw(Editor& editor, const Input& input, bool* open);

private:
    struct Capture {
        std::size_t action = 0;
        bool gamepad = false;
        int sinceFrame = 0;
    };
    std::optional<Capture> capture_;
    std::string newName_;
    std::string error_;
};

// Máquina de estados de animação da entidade selecionada (ou do modelo filho dela):
// grafo com estados e transições, parâmetros, eventos e o estado ativo durante o jogo.
class AnimationPanel {
public:
    void draw(Editor& editor, bool* open);

private:
    enum class Pick { None, State, Transition };
    static constexpr std::size_t kAnyIndex = static_cast<std::size_t>(-1);

    void drawParams(Editor& editor, AnimationGraph& graph, const AnimatorStateComponent* live);
    void drawEvents(Editor& editor, AnimationGraph& graph, const GpuModel* model);
    void drawGraph(Editor& editor, AnimatorComponent& animator, const GpuModel* model,
                   const AnimatorStateComponent* live);
    void drawSelection(Editor& editor, AnimationGraph& graph, const GpuModel* model);

    UUID entity_ = UUID::null();
    Pick pick_ = Pick::None;
    std::size_t index_ = 0;
    glm::vec2 pan_{260.0f, 60.0f};
    bool fitPending_ = true;
    std::optional<std::size_t> dragging_;
    bool dragMoved_ = false;
    std::optional<std::size_t> linkFrom_; // criando transição a partir deste estado (kAnyIndex = qualquer)
    std::optional<std::size_t> menuNode_;
    std::optional<std::size_t> menuTransition_;
    bool menuAny_ = false;
    glm::vec2 menuAt_{0.0f};
    std::string renameBuffer_;
    std::size_t renameIndex_ = 0;
};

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
    void draw(Editor& editor, SceneRenderer& renderer, bool* open);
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

// Editor de código dos scripts Lua: abas, realce de sintaxe, números de linha, erros
// marcados na linha (de sintaxe enquanto digita e os do jogo rodando), busca e troca,
// ir para a linha, autocompletar da API da engine e salvar com recarga no jogo.
class CodePanel {
public:
    void draw(Editor& editor, bool* open, ImFont* monospace);

private:
    struct Tab {
        std::filesystem::path path;   // absoluto
        std::string relative;         // "scripts/porta.lua": como aparece nos erros
        std::string title;
        code::CodeDocument doc;
        std::filesystem::file_time_type diskTime{};
        bool externalChange = false;  // mudou no disco enquanto havia alterações aqui
        bool missing = false;         // o arquivo foi apagado ou movido para fora
        double checkTime = 0.0;       // última conferência do arquivo no disco

        // Realce: estado no começo de cada linha (comentários e textos longos).
        std::vector<code::LineState> lineStates;
        std::uint64_t statesRevision = 0;
        int widestColumn = 0;

        // Erros
        std::uint64_t checkedRevision = 0;
        double editedAt = 0.0;
        std::optional<code::ErrorLocation> syntaxError;
        std::optional<code::ErrorLocation> runtimeError;

        bool scrollToCursor = false;
        bool centerCursor = false;
    };
    struct Completion {
        bool open = false;
        std::vector<code::Completion> items;
        int selected = 0;
        code::Range range; // texto que a sugestão troca
    };

    void attach(Editor& editor);
    Tab* openTab(Editor& editor, const std::filesystem::path& path, int line, bool select);
    void closeTab(Editor& editor, std::size_t index);
    bool saveTab(Editor& editor, Tab& tab);
    bool saveAll(Editor& editor);
    void rememberTabs(Editor& editor);
    void followMoves(Editor& editor);
    void watchFiles(Editor& editor);
    void scanLog(Editor& editor);
    void checkSyntax(Tab& tab, bool now);
    void updateLineStates(Tab& tab);

    void drawToolbar(Editor& editor);
    void drawScriptList(Editor& editor);
    void drawEmpty(Editor& editor);
    void drawBanners(Editor& editor, Tab& tab);
    void drawFindBar(Tab& tab);
    void drawCode(Editor& editor, Tab& tab, ImFont* monospace);
    void drawStatus(Editor& editor, Tab& tab);
    void drawCompletion(Tab& tab, ImVec2 cursorScreen, float lineHeight);
    void drawModals(Editor& editor);
    void handleKeys(Editor& editor, Tab& tab, unsigned int id, int pageLines);
    void updateCompletion(Tab& tab, bool force);
    void acceptCompletion(Tab& tab);
    void findNext(Tab& tab, bool forward);
    Tab* activeTab();

    std::vector<std::unique_ptr<Tab>> tabs_;
    Tab* active_ = nullptr;
    Tab* selectRequest_ = nullptr;   // aba a selecionar no próximo quadro
    bool attached_ = false;
    bool focusWindow_ = false;
    bool focusCode_ = false;         // devolve o teclado ao texto
    bool closeActive_ = false;       // Ctrl+W: fecha a aba aberta depois de desenhá-la
    bool editing_ = false;           // o texto tem o teclado
    bool dragging_ = false;
    bool gutterDrag_ = false;
    int gutterAnchor_ = 0;
    double blinkStart_ = 0.0;
    double lastLogTime_ = -1.0;

    // Busca
    bool findOpen_ = false;
    bool replaceOpen_ = false;
    bool focusFind_ = false;
    std::string findText_;
    std::string replaceText_;
    code::FindOptions findOptions_;

    bool openGoto_ = false;
    int gotoLine_ = 1;
    Completion completion_;

    std::optional<std::size_t> closeRequest_; // aba com alterações esperando a resposta
    std::vector<std::filesystem::path> scriptList_;
    std::string scriptFilter_;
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
    // Pontos da zona de câmera selecionada (trilho, câmera fixa): arrastar no viewport.
    // Devolve true quando o mouse está sobre um ponto ou arrastando (o gizmo cede).
    bool editCameraPoints(Editor& editor, const ImVec2& origin, const ImVec2& size);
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
    int draggingPoint_ = -1; // índice no trilho; -2 = posição da câmera fixa
    glm::vec3 dragPlanePoint_{0.0f};
    glm::vec3 dragPlaneNormal_{0.0f, 0.0f, 1.0f};
    std::uint64_t framedGeneration_ = 0;
    enum class Drag { None, Orbit, Look, Pan } drag_ = Drag::None;
    float speedHintTime_ = 0.0f;
    std::optional<glm::vec3> orbitPivot_; // fixado ao começar a girar // mostra a velocidade do voo por um instante depois de mudar
};

} // namespace izi::editor
