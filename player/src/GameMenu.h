#pragma once

#include <izi/scene/InputMap.h>

#include <filesystem>
#include <optional>
#include <string>

union SDL_Event;

namespace izi {
class Input;
class Window;
class RenderDevice;
struct FrameContext;
} // namespace izi

// Menu de pausa do jogo (Esc ou Start): continuar, controles, tela cheia, sair.
// Na tela de controles o jogador troca a tecla ou o botão de cada ação; a troca fica nas
// preferências dele (fora da pasta do jogo) e vale nas próximas vezes que abrir o jogo.
class GameMenu {
public:
    GameMenu(izi::Window& window, izi::RenderDevice& device, std::string title,
             std::filesystem::path preferencesFile);
    ~GameMenu();
    GameMenu(const GameMenu&) = delete;
    GameMenu& operator=(const GameMenu&) = delete;

    // Mapa do projeto; as trocas salvas do jogador são aplicadas por cima.
    void setProjectMap(const izi::InputMap& map);
    const izi::InputMap& map() const { return map_; }

    void processEvent(const SDL_Event& event);

    struct Result {
        bool paused = false;  // o jogo não anda neste quadro
        bool restart = false; // "Reiniciar fase" (modo de desenvolvimento)
        bool quit = false;
    };
    // No começo do quadro (onUpdate): abre/fecha com Esc ou Start e monta a interface.
    Result update(izi::Input& input, izi::Window& window, bool developer, bool gpuTiming = false);
    void render(const izi::FrameContext& frame); // por cima da cena, se o menu estiver aberto

    bool isOpen() const { return open_; }

    // Painel de desempenho no canto (F3): FPS, tempo do quadro e das partes do jogo.
    void toggleStats() { stats_ = !stats_; }
    bool statsVisible() const { return stats_; }

private:
    enum class Page { Main, Controls };
    struct Capture {
        std::size_t action = 0;
        bool gamepad = false;
        int sinceFrame = 0;
    };

    void drawMain(izi::Window& window, bool developer, Result& result);
    void drawControls();
    void drawStats(bool gpuTiming);
    void finishCapture(izi::Input& input);
    void savePreferences();
    void setNavigation(bool enabled);

    izi::InputMap projectMap_ = izi::InputMap::defaults();
    izi::InputMap map_ = izi::InputMap::defaults();
    std::filesystem::path preferencesFile_;
    std::string title_;
    bool open_ = false;
    bool drew_ = false; // houve interface neste quadro (render desenha)
    bool stats_ = false;
    Page page_ = Page::Main;
    bool focusFirst_ = false; // página nova: o foco vai para o primeiro item
    std::optional<Capture> capture_;
    std::string notice_;
};
