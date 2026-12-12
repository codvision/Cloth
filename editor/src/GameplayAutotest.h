#pragma once

// Autoteste das janelas de gameplay no editor de verdade (janela, ImGui e docking):
//
//   iziengine-editor --autoteste-gameplay
//
// Abre as seis janelas, cria Actors pelos mesmos comandos dos menus, edita, renomeia,
// salva e reabre, joga, para e troca de cena, conferindo a cada passo o que as janelas
// mostram. Escreve o resultado no log e sai com código 0 (tudo certo) ou 1.

#include <functional>
#include <string>
#include <vector>

namespace izi {
class Application;
}

namespace izi::editor {

class Editor;
class GameplayWindows;

int& autotestExitCode();

class GameplayAutotest {
public:
    GameplayAutotest(Editor& editor, GameplayWindows& windows, Application& app);
    ~GameplayAutotest();

    // Uma vez por quadro, depois de desenhar a interface.
    void update();

private:
    struct Step {
        std::string name;
        std::function<void()> run;
        int waitFrames = 3; // quadros desenhados antes do próximo passo
    };
    void check(bool condition, const std::string& what);
    void build();

    Editor& editor_;
    GameplayWindows& windows_;
    Application& app_;
    std::vector<Step> steps_;
    std::size_t next_ = 0;
    int wait_ = 5; // deixa o layout padrão montar
    double delay_ = 0.0;     // IZI_AUTOTEST_DELAY (ms): pausa entre passos, para capturas de tela
    double stepStart_ = 0.0;
    int checks_ = 0;
    std::vector<std::string> failures_;
    std::string current_;
};

} // namespace izi::editor
