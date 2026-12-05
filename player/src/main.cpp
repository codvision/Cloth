// iziengine-player: executa uma cena como jogo.
//   iziengine-player [arquivo.izscene]
// Sem arquivo, roda a cena de demonstração.
//   A/D ou setas: andar   Espaço/W/↑: pular   R: reiniciar   Esc: sair

#include <izi/Izi.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h> // no Windows, cria o WinMain que chama o main()

#include <cstring>
#include <filesystem>
#include <memory>

namespace {

class GameLayer final : public izi::Layer {
public:
    explicit GameLayer(std::filesystem::path scenePath)
        : Layer("Jogo"), scenePath_(std::move(scenePath)) {}

    void onAttach() override {
        renderer_ = std::make_unique<izi::SceneRenderer>(app().renderDevice());
        izi::AssetManager& assets = app().renderDevice().assets();
        audio_ = std::make_unique<izi::SceneAudio>(
            app().audio().mixer(), [&assets](const std::string& path) { return assets.audioClip(path); });
        target_ = std::make_unique<izi::RenderTarget>(app().renderDevice(),
                                                      izi::RenderTarget::Kind::Swapchain);
        loadScene();
    }

    void onDetach() override {
        audio_.reset();
        target_.reset();
        renderer_.reset();
    }

    void onUpdate(float dt) override {
        const izi::Input& input = app().input();
        if (input.pressed(SDL_SCANCODE_ESCAPE)) {
            app().quit();
        }
        if (input.pressed(SDL_SCANCODE_R) || input.pressed(SDL_GAMEPAD_BUTTON_START)) {
            loadScene();
        }
        app().renderDevice().assets().checkForChanges(); // modelos editados aparecem na hora
        scene_.update(dt, input.playerInput());
        audio_->update(scene_, dt);
    }

    void onFixedUpdate(float dt) override { scene_.fixedUpdate(dt); }
    void onLateUpdate(float dt, float alpha) override { scene_.lateUpdate(dt, alpha); }

    void onRender(izi::FrameContext& frame) override {
        target_->useSwapchain(frame.swapchain, frame.swapchainSize);
        renderer_->render(frame.commandBuffer, *target_, scene_,
                          scene_.activeCamera().value_or(izi::CameraData{}));
    }

private:
    void loadScene() {
        if (audio_) {
            audio_->stopAll(); // recomeçar a fase recomeça os sons
        }
        std::string error;
        if (!scenePath_.empty()) {
            // Assets e scripts da cena ("modelos/x.glb") são relativos à pasta do projeto.
            const std::filesystem::path root = izi::project::findRoot(scenePath_);
            app().renderDevice().assets().setRoot(root);
            scene_.setScriptLoader(izi::fileScriptLoader(root));
        }
        if (scenePath_.empty()) {
            izi::buildDemoScene(scene_);
        } else if (!izi::SceneSerializer::load(scene_, scenePath_, &error)) {
            izi::log::error("{} (usando a cena de demonstração)", error);
            izi::buildDemoScene(scene_);
        }
        scene_.beginPlay();
        app().window().setTitle("IziEngine — " + scene_.name());
        izi::log::info("Cena '{}' carregada: {} entidades", scene_.name(), scene_.entityCount());
    }

    std::filesystem::path scenePath_;
    izi::Scene scene_;
    std::unique_ptr<izi::SceneRenderer> renderer_;
    std::unique_ptr<izi::RenderTarget> target_;
    std::unique_ptr<izi::SceneAudio> audio_;
};

class PlayerApp final : public izi::Application {
public:
    explicit PlayerApp(std::filesystem::path scenePath)
        : Application(izi::AppConfig{.title = "IziEngine"}), scenePath_(std::move(scenePath)) {}

protected:
    void onInit() override { emplaceLayer<GameLayer>(scenePath_); }

private:
    std::filesystem::path scenePath_;
};

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path scenePath;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            SDL_Log("Uso: iziengine-player [cena.izscene]");
            return 0;
        }
        scenePath = argv[i];
    }
    PlayerApp app(scenePath);
    return app.run();
}
