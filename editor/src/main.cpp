// iziengine-editor: editor visual da IziEngine.

#include "EditorLayer.h"

#include <izi/app/Application.h>

namespace {

class EditorApp final : public izi::Application {
public:
    EditorApp()
        : Application(izi::AppConfig{.title = "IziEngine", .width = 1600, .height = 900, .maximized = true}) {}

protected:
    void onInit() override { emplaceLayer<izi::editor::EditorLayer>(); }
};

} // namespace

int main() {
    EditorApp app;
    return app.run();
}
