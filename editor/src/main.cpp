// iziengine-editor: editor visual da IziEngine.
//
//   iziengine-editor                     abre com a cena de demonstração
//   iziengine-editor <pasta do projeto>  usa a pasta como projeto
//   iziengine-editor <cena.izscene>      abre a cena (e o projeto dela)

#include "EditorLayer.h"

#include <izi/app/Application.h>
#include <izi/core/Text.h>

#include <SDL3/SDL_main.h> // no Windows, cria o WinMain que chama o main()

#include <filesystem>
#include <string>

namespace {

class EditorApp final : public izi::Application {
public:
    explicit EditorApp(std::filesystem::path startPath)
        : Application(izi::AppConfig{.title = "IziEngine", .width = 1600, .height = 900, .maximized = true}),
          startPath_(std::move(startPath)) {}

protected:
    void onInit() override { emplaceLayer<izi::editor::EditorLayer>(startPath_); }

private:
    std::filesystem::path startPath_;
};

} // namespace

int main(int argc, char** argv) {
    // O SDL_main entrega o argv em UTF-8 (no Windows, path(char*) leria como ANSI).
    EditorApp app(argc > 1 ? izi::text::toPath(argv[1]) : std::filesystem::path());
    return app.run();
}
