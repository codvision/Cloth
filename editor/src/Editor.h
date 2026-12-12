#pragma once

#include "Settings.h"
#include "UndoStack.h"
#include "gameplay/GameplayModel.h"

#include <izi/asset/GamePackage.h>
#include <izi/audio/SceneAudio.h>
#include <izi/core/Log.h>
#include <izi/scene/InputMap.h>
#include <izi/scene/Scene.h>

#include <cstdint>
#include <deque>
#include <unordered_map>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace izi {
class Application;
class AssetManager;
}

namespace izi::editor {

enum class Mode { Edit, Play, Paused };
enum class GizmoTool { Select, Translate, Rotate, Scale };

enum class EntityPreset {
    Empty,
    Cube,
    Sphere,
    Cylinder,
    Platform,
    Character,
    Camera,
    Backdrop,
    ForegroundSilhouette,
    Lamp,
    Sound,
    PhysicsCrate,
    PhysicsBall,
    Ramp,
    Spotlight,
    CameraZone,
    Trigger,
    LightProbes,
    ReverbZone,
    Bridge,
    Rope,
    Lever,
    // Actors do gameplay framework: menu Gameplay (gameplay::Preset, Editor::createGameplay).
};
inline constexpr EntityPreset kAllPresets[] = {
    EntityPreset::Empty,     EntityPreset::Cube,     EntityPreset::Sphere,
    EntityPreset::Cylinder,  EntityPreset::Platform, EntityPreset::Character,
    EntityPreset::PhysicsCrate, EntityPreset::PhysicsBall, EntityPreset::Ramp,
    EntityPreset::Bridge,    EntityPreset::Rope,     EntityPreset::Lever,
    EntityPreset::Camera,    EntityPreset::CameraZone, EntityPreset::Trigger, EntityPreset::Lamp,     EntityPreset::Spotlight, EntityPreset::LightProbes, EntityPreset::Sound, EntityPreset::ReverbZone,
    EntityPreset::Backdrop,  EntityPreset::ForegroundSilhouette,
};
const char* presetLabel(EntityPreset preset);

struct ToolSettings {
    GizmoTool gizmo = GizmoTool::Translate;
    bool snap = false;
    bool gameCameraInPlay = true;    // no modo de jogo, mostra a câmera do jogo
    bool showGrid = true;            // grade do chão (z = 0)
    bool showColliders = false;      // contorno de todos os colisores (a seleção sempre mostra)
    float snapMove = 0.5f;
    float snapRotate = 15.0f;
    float snapScale = 0.25f;
};

struct Toast {
    std::string text;
    double createdAt = 0.0;
    bool error = false;
};

// Estado e comandos do editor. Não desenha nada: os painéis leem e chamam o Editor.
class Editor {
public:
    explicit Editor(Application& app);
    ~Editor();

    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    Application& app() { return app_; }
    Scene& scene() { return scene_; }
    ToolSettings& tools() { return tools_; }
    EditorSettings& settings() { return settings_; }
    void saveSettings(); // grava as preferências (inclui o estado das ferramentas)

    void beginFrame(); // no início de cada quadro de interface

    // Muda sempre que a cena inteira é trocada (nova, aberta): a vista reenquadra.
    std::uint64_t sceneGeneration() const { return sceneGeneration_; }

    // ---- Seleção ---------------------------------------------------------
    Entity selected();
    void select(Entity entity);
    void clearSelection() { selection_ = UUID::null(); }
    void requestFocusOnSelection() { focusRequested_ = true; }
    void requestAnimationWindow() { animationWindowRequested_ = true; }
    bool consumeAnimationWindowRequest() { return std::exchange(animationWindowRequested_, false); }
    bool consumeFocusRequest() { return std::exchange(focusRequested_, false); }

    // ---- Edição com desfazer --------------------------------------------
    // Chame logo após um widget ImGui que altera a cena.
    void trackItem(const char* undoLabel, bool changed);
    // Para edições contínuas fora de widgets (ex.: arrastar o gizmo).
    void beginContinuousEdit();
    void endContinuousEdit(const char* undoLabel);
    // Executa uma alteração estrutural (criar, excluir, renomear...) com desfazer.
    template <class F>
    void execute(const std::string& undoLabel, F&& action) {
        std::string before = isEditing() ? currentState() : std::string();
        action();
        if (isEditing()) {
            pushUndo(undoLabel, std::move(before));
        }
        markDirty();
    }
    void markDirty();

    bool canUndo() const { return isEditing() && undo_.canUndo(); }
    bool canRedo() const { return isEditing() && undo_.canRedo(); }
    const std::string& undoLabel() const { return undo_.undoLabel(); }
    const std::string& redoLabel() const { return undo_.redoLabel(); }
    void undo();
    void redo();

    // ---- Entidades ------------------------------------------------------
    Entity createEntity(EntityPreset preset);
    // ---- Gameplay (Actors com tipo; ver docs/GAMEPLAY.md) ------------------
    // Cria pelo modelo das janelas (a mesma fábrica do jogo), com desfazer: insere na cena,
    // seleciona e abre a janela especializada do que foi criado.
    Entity createGameplay(gameplay::Preset preset, bool openWindow = true);
    // Actor de um tipo registrado qualquer (inclusive os do projeto), com desfazer.
    Entity createActorOfType(const std::string& type, bool openWindow = true);
    // Pede para abrir (e focar) uma janela de gameplay; `section` escolhe a aba (-1 = manter).
    struct GameplayWindowRequest {
        gameplay::Window window = gameplay::Window::ActorManager;
        int section = -1;
    };
    void openGameplayWindow(gameplay::Window window, int section = -1) {
        gameplayRequests_.push_back({window, section});
    }
    std::vector<GameplayWindowRequest> takeGameplayWindowRequests() { return std::exchange(gameplayRequests_, {}); }
    // Padrões dos tipos de Actor (para "mudou do padrão"); refeito quando a cena é trocada.
    gameplay::TypeDefaults& typeDefaults() { return typeDefaults_; }
    void duplicateSelected();
    void deleteSelected();
    void setSpawnPoint(const glm::vec3& point) { spawnPoint_ = point; }
    const glm::vec3& spawnPoint() const { return spawnPoint_; }

    // Cria uma entidade que usa um modelo do projeto (caminho relativo), com desfazer.
    Entity createModelEntity(const std::string& modelPath, const glm::vec3& position);
    // Cria uma entidade com um som do projeto (posicional, em laço), com desfazer.
    Entity createSoundEntity(const std::string& clipPath, const glm::vec3& position);

    // ---- Scripts ---------------------------------------------------------
    // Propriedades e erro de um script do projeto (relido quando o arquivo muda).
    const ScriptInfo& scriptInfo(const std::string& path);
    // Cria scripts/<nome>.lua a partir do modelo e devolve o caminho relativo (vazio se falhar).
    std::string createScript(const std::string& baseName, bool trigger = false);
    // O mesmo numa pasta qualquer do projeto (caminho absoluto do arquivo, ou vazio).
    std::filesystem::path createScriptIn(const std::filesystem::path& folder, const std::string& baseName,
                                         bool trigger = false);
    // Anexa (ou troca) o script da entidade, com desfazer.
    void attachScript(Entity entity, const std::string& path);
    // Abre um arquivo do projeto no programa padrão do sistema (editor de texto, por exemplo).
    void openInSystem(const std::filesystem::path& path);

    // ---- Código (painel "Código") -----------------------------------------
    // Abre um script no editor de código do próprio editor (ou no programa do sistema, se
    // a preferência pedir). `line` começa em 1; 0 = onde o cursor estava.
    struct CodeRequest {
        std::filesystem::path path; // absoluto
        int line = 0;
    };
    void openCode(const std::filesystem::path& path, int line = 0);
    std::optional<CodeRequest> takeCodeRequest();
    // O painel informa os scripts com alterações e como salvar todos (perguntado ao sair).
    void setCodeHooks(std::function<std::vector<std::string>()> unsaved, std::function<bool()> saveAll);
    std::vector<std::string> unsavedCode() const;
    // Arquivos renomeados ou movidos pelo painel Assets: as abas do código acompanham.
    struct AssetMove {
        std::filesystem::path from; // absolutos
        std::filesystem::path to;
    };
    std::vector<AssetMove> takeAssetMoves() { return std::exchange(assetMoves_, {}); }

    // ---- Hierarquia -----------------------------------------------------
    enum class Placement { Inside, Before, After };
    // Move `entity` para dentro, antes ou depois de `target` (com desfazer). Recusa ciclos e
    // personagens com pai, avisando o motivo.
    bool moveEntity(Entity entity, Entity target, Placement placement);
    // Torna `entity` raiz na camada indicada (soltar no cabeçalho da camada).
    void moveToLayer(Entity entity, DepthLayer layer);

    // ---- Área de transferência e prefabs --------------------------------
    void copySelected();
    void cutSelected();
    void paste();
    // Grava em prefabs/<nome>.izprefab. A entidade vira uma instância ligada ao arquivo.
    void savePrefab(Entity root);
    // ---- Prefabs ligados (a entidade ou um ancestral é instância de um prefab)
    // Grava a instância no arquivo do prefab: as outras instâncias acompanham.
    void applyPrefab(Entity entity);
    // Volta a instância ao que está no prefab (menos posição e rotação).
    void revertPrefab(Entity entity);
    // A instância vira entidades comuns.
    void unlinkPrefab(Entity entity);
    // O que a instância (raiz) mudou em relação ao prefab, legível ("Porta: luz.intensidade").
    // Vazio se não mudou nada; nullopt se o arquivo do prefab não existe.
    std::optional<std::vector<std::string>> prefabChanges(Entity root);

    // ---- Controles do jogo (ações nomeadas, no arquivo do projeto)
    const InputMap& inputMap();
    void setInputMap(InputMap map); // grava no projeto
    // Instancia um prefab do projeto (caminho relativo). `place` recebe a posição da raiz
    // no arquivo e devolve onde ela deve ficar (o resto do grupo acompanha). Sem `place`,
    // o prefab aparece onde foi salvo.
    using PlaceFn = std::function<glm::vec3(const glm::vec3& savedPosition)>;
    Entity instantiatePrefab(const std::string& prefabPath, const PlaceFn& place = {});
    // Atalho: X/Y no ponto indicado, mantendo a profundidade (Z) do prefab.
    Entity instantiatePrefabAt(const std::string& prefabPath, const glm::vec3& point) {
        return instantiatePrefab(prefabPath, [point](const glm::vec3& saved) {
            return glm::vec3(point.x, point.y, saved.z);
        });
    }

    // ---- Projeto e assets -----------------------------------------------
    AssetManager& assets();
    const std::filesystem::path& projectRoot();
    void setProjectRoot(const std::filesystem::path& root);
    void chooseProjectFolder();   // diálogo: abrir pasta de projeto
    void chooseNewProjectFolder(); // diálogo: criar projeto numa pasta
    void createProject(const std::filesystem::path& root);
    void importModel();           // diálogo: copiar um modelo (modelos/) ou som (sons/) para o projeto

    // ---- Arquivos e pastas do projeto (painel Assets) ---------------------
    // Renomear e mover atualizam as referências: cenas e prefabs do projeto, a cena aberta,
    // o histórico de desfazer e o caminho da cena atual. Devolvem onde o item ficou.
    std::optional<std::filesystem::path> renameAsset(const std::filesystem::path& path, const std::string& newName);
    // Move vários itens para `folder`; devolve os caminhos novos (os que deram certo).
    std::vector<std::filesystem::path> moveAssets(const std::vector<std::filesystem::path>& paths,
                                                  const std::filesystem::path& folder);
    std::optional<std::filesystem::path> duplicateAsset(const std::filesystem::path& path);
    // Manda para a Lixeira do Windows (dá para restaurar pelo Explorer).
    void trashAssets(const std::vector<std::filesystem::path>& paths);
    std::optional<std::filesystem::path> createAssetFolder(const std::filesystem::path& parent);
    std::optional<std::filesystem::path> createSceneFile(const std::filesystem::path& folder);
    std::optional<std::filesystem::path> createScriptFile(const std::filesystem::path& folder);
    // Copia arquivos ou pastas de fora para `folder` (sem criar nada na cena).
    std::vector<std::filesystem::path> importFiles(const std::vector<std::filesystem::path>& sources,
                                                   const std::filesystem::path& folder);
    // Diálogo do sistema (vários arquivos) para copiar para `folder`.
    void importFilesDialog(const std::filesystem::path& folder);
    // Abre o Explorer com o item selecionado.
    void revealInSystem(const std::filesystem::path& path);
    // Arquivos soltos na janela vindos do Explorer, à espera de quem os recebe (painel
    // Assets ou a cena); os que sobram vão para a pasta padrão de cada tipo.
    struct Drop {
        std::filesystem::path path;
        float x = 0.0f;
        float y = 0.0f;
    };
    void queueDrop(Drop drop) { drops_.push_back(std::move(drop)); }
    std::vector<Drop> takeDropsInside(float minX, float minY, float maxX, float maxY);
    void processDrops(); // no fim do quadro de interface

    // ---- Arquivos -------------------------------------------------------
    enum class PendingAction { None, NewScene, NewDemo, Open, OpenPath, Quit };
    enum class PendingChoice { Save, Discard, Cancel };

    // O que um diálogo de arquivo (do sistema ou do editor) está pedindo.
    enum class DialogKind { OpenScene, SaveScene, OpenProject, NewProject, ImportModel, ImportFiles, ExportFolder };

    void newScene(bool demo);
    void openScene();
    void openScenePath(const std::filesystem::path& path); // pergunta antes se houver alterações
    bool saveScene();
    void saveSceneAs();
    void requestQuit();
    bool isDirty() const { return dirty_; }
    std::string displayName() const;

    PendingAction pendingAction() const { return pending_; }
    void resolvePending(PendingChoice choice);

    // Caixa de caminho do próprio editor, usada se o diálogo do sistema não estiver disponível.
    struct PathPrompt {
        bool open = false;
        DialogKind kind = DialogKind::OpenScene;
        std::string path;
    };
    PathPrompt& pathPrompt() { return pathPrompt_; }
    void submitPathPrompt();

    // ---- Exportar o jogo -------------------------------------------------
    // Rascunho da janela "Exportar jogo": preenchido com o que foi usado da última vez
    // (guardado no arquivo do projeto) ou com padrões sensatos.
    struct ExportDraft {
        GameManifest manifest;
        std::string output;               // pasta de destino
        std::vector<std::string> scenes;  // cenas do projeto (relativas), para escolher a inicial
        std::optional<PackageReport> report; // resultado da última exportação
    };
    ExportDraft& exportDraft() { return exportDraft_; }
    void prepareExport();
    void chooseExportFolder(); // diálogo do sistema; sem ele, digita-se o caminho
    // Salva a cena aberta (se tiver alterações) e começa a exportação em segundo plano.
    void startExport();
    bool isExporting() const { return exportTask_.valid(); }
    // Onde o editor encontra o player e os shaders compilados (ao lado do próprio executável).
    static std::filesystem::path playerExecutablePath();
    static std::filesystem::path shaderDirectory();

    // ---- Execução -------------------------------------------------------
    Mode mode() const { return mode_; }
    bool isEditing() const { return mode_ == Mode::Edit; }
    void play();
    void togglePause();
    void stop();
    void stepFrame();
    bool consumeStep() { return std::exchange(stepRequested_, false); }

    // ---- Áudio ----------------------------------------------------------
    void updateAudio(float dt);        // a cada quadro: sons da cena no modo de jogo
    void previewAudio(const std::string& path); // ouvir um som do projeto (para o anterior)
    void stopPreview();
    bool isPreviewing(const std::string& path) const;
    void applyVolume(); // volume e mudo das preferências no mixer

    // ---- Luz indireta (GI) -----------------------------------------------
    // O inspetor pede; a EditorLayer assa um pouco a cada quadro (GiBaker).
    struct GiBakeStatus {
        bool running = false;
        UUID volume = UUID::null();
        int bounce = 0;        // rebatida atual (1..bounces)
        int bounces = 0;
        float progress = 0.0f; // 0..1 do total
    };
    void requestGiBake(UUID volume) { giBakeRequest_ = volume; }
    UUID consumeGiBakeRequest() { return std::exchange(giBakeRequest_, UUID::null()); }
    void cancelGiBake() { giBakeCancel_ = true; }
    bool consumeGiBakeCancel() { return std::exchange(giBakeCancel_, false); }
    GiBakeStatus& giBakeStatus() { return giBake_; }
    const std::filesystem::path& scenePath() const { return scenePath_; }

    // ---- Avisos ---------------------------------------------------------
    void notify(std::string text, bool error = false);
    const std::deque<Toast>& toasts() const { return toasts_; }
    log::MemorySink& logSink() { return *logSink_; }

    struct DialogMailbox; // detalhe de implementação (respostas dos diálogos de arquivo)

private:
    std::string currentState() const;
    void pushUndo(const std::string& label, std::string before, bool mergeable = false);
    void restore(const std::string& state, UUID selection);
    void perform(PendingAction action);
    void resetScene(bool demo);
    bool saveTo(std::filesystem::path path);
    bool loadFrom(const std::filesystem::path& path);
    void showFileDialog(DialogKind kind);
    void handleDialogPath(DialogKind kind, const std::filesystem::path& path);
    void importModelFrom(const std::filesystem::path& source);
    void processDialogResults();
    void updateWindowTitle();
    Entity buildPreset(EntityPreset preset);
    void importAudioFrom(const std::filesystem::path& source);
    void followRenamedAsset(const std::filesystem::path& from, const std::filesystem::path& to);
    bool refuseWhilePlaying();

    Application& app_;
    Scene scene_;
    std::uint64_t sceneGeneration_ = 1;
    ToolSettings tools_;
    EditorSettings settings_;
    UUID selection_ = UUID::null();
    bool focusRequested_ = false;
    bool animationWindowRequested_ = false;

    UndoStack undo_;
    std::uint64_t version_ = 1;          // muda a cada alteração da cena
    std::uint64_t snapshotVersion_ = 0;
    std::string frameSnapshot_;          // cena no início do quadro (estado "antes")
    std::string pendingBefore_;
    bool editPending_ = false;

    std::filesystem::path scenePath_;
    std::filesystem::path pendingPath_;
    bool dirty_ = false;
    PendingAction pending_ = PendingAction::None;
    PathPrompt pathPrompt_;
    std::shared_ptr<DialogMailbox> mailbox_;
    std::string windowTitle_;

    Mode mode_ = Mode::Edit;
    std::string playSnapshot_;
    bool stepRequested_ = false;
    UUID giBakeRequest_ = UUID::null();
    bool giBakeCancel_ = false;
    GiBakeStatus giBake_;

    glm::vec3 spawnPoint_{0.0f, 0.0f, 0.0f};
    std::deque<Toast> toasts_;
    std::shared_ptr<log::MemorySink> logSink_;

    std::unique_ptr<SceneAudio> sceneAudio_;
    VoiceId previewVoice_ = 0;
    std::string previewPath_;

    struct CachedScript {
        std::filesystem::file_time_type time{};
        ScriptInfo info;
    };
    std::unordered_map<std::string, CachedScript> scriptCache_;

    // Prefabs usados por instâncias na cena: o texto da última sincronização (base para
    // saber o que cada instância mudou) e a data do arquivo.
    struct CachedPrefab {
        std::string text;
        std::filesystem::file_time_type time{};
    };
    std::unordered_map<std::string, CachedPrefab> prefabCache_;
    double prefabCheckAt_ = 0.0;
    InputMap inputMap_ = InputMap::defaults();
    std::filesystem::path inputMapRoot_; // projeto de onde inputMap_ foi lido
    struct PrefabChanges {
        UUID root;
        std::uint64_t version = 0;
        std::optional<std::vector<std::string>> changes;
    } prefabChanges_;
    std::optional<CachedPrefab> readPrefab(const std::string& path);
    // Sincroniza as instâncias de prefabs ainda não vistos (cena aberta, colada) e as de
    // arquivos que mudaram. Devolve quantas instâncias mudaram.
    int syncPrefabs();
    // Leva `text` (novo conteúdo de `path`) às instâncias, menos `except`.
    int propagatePrefab(const std::string& path, const std::string& text, Entity except = {});
    void recordPrefabOverrides();

    std::vector<Drop> drops_;
    std::deque<CodeRequest> codeRequests_;
    std::function<std::vector<std::string>()> unsavedCodeHook_;
    std::function<bool()> saveAllCodeHook_;
    std::vector<AssetMove> assetMoves_;
    std::filesystem::path importTarget_; // pasta do diálogo "Importar arquivos"

    ExportDraft exportDraft_;
    std::vector<GameplayWindowRequest> gameplayRequests_;
    gameplay::TypeDefaults typeDefaults_;
    std::future<PackageReport> exportTask_;
    void finishExport();
};

} // namespace izi::editor
