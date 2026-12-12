// iziengine-editor: editor visual da IziEngine.
//
//   iziengine-editor                     abre com a cena de demonstração
//   iziengine-editor <pasta do projeto>  usa a pasta como projeto
//   iziengine-editor <cena.izscene>      abre a cena (e o projeto dela)
//   iziengine-editor --autoteste-gameplay  percorre as janelas de gameplay e sai (0 = ok)

#include "EditorLayer.h"
#include "GameplayAutotest.h"

#include <izi/app/Application.h>
#include <izi/core/Text.h>

#include <SDL3/SDL_main.h> // no Windows, cria o WinMain que chama o main()

#include <filesystem>
#include <string>

namespace {

class EditorApp final : public izi::Application {
public:
    EditorApp(std::filesystem::path startPath, bool autotest)
        : Application(izi::AppConfig{.title = "IziEngine", .width = 1600, .height = 900, .maximized = true}),
          startPath_(std::move(startPath)), autotest_(autotest) {}

protected:
    void onInit() override { emplaceLayer<izi::editor::EditorLayer>(startPath_, autotest_); }

private:
    std::filesystem::path startPath_;
    bool autotest_ = false;
};

} // namespace

int main(int argc, char** argv) {
    // O SDL_main entrega o argv em UTF-8 (no Windows, path(char*) leria como ANSI).
    std::filesystem::path start;
    bool autotest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--autoteste-gameplay") {
            autotest = true;
        } else if (start.empty()) {
            start = izi::text::toPath(argv[i]);
        }
    }
    EditorApp app(std::move(start), autotest);
    const int code = app.run();
    return autotest ? izi::editor::autotestExitCode() : code;
}
