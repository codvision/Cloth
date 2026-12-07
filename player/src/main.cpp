// iziengine-player: executa uma cena como jogo.
//   iziengine-player [arquivo.izscene]
//
// Sem arquivo:
//   - com um jogo.json ao lado do executável (jogo exportado pelo editor), abre o jogo;
//   - senão, roda a cena de demonstração.
//
//   WASD ou setas: andar (W/↑ entra na cena)   Espaço: pular   E: ação   F11/Alt+Enter: tela cheia
//   R: reiniciar (só no modo de desenvolvimento)   Esc: sai da tela cheia / sai do jogo

#include <izi/Izi.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h> // no Windows, cria o WinMain que chama o main()

#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>

namespace {

// O que abrir: uma cena solta (desenvolvimento) ou um jogo exportado.
struct Launch {
    std::filesystem::path scenePath;
    std::filesystem::path projectRoot; // vazio: procura a partir da cena
    std::optional<izi::GameManifest> game;
};

class GameLayer final : public izi::Layer {
public:
    explicit GameLayer(Launch launch) : Layer("Jogo"), launch_(std::move(launch)), scenePath_(launch_.scenePath) {}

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
        izi::Window& window = app().window();
        const bool alt = input.down(SDL_SCANCODE_LALT) || input.down(SDL_SCANCODE_RALT);
        if (input.pressed(SDL_SCANCODE_F11) || (alt && input.pressed(SDL_SCANCODE_RETURN))) {
            window.setFullscreen(!window.isFullscreen());
        }
        if (input.pressed(SDL_SCANCODE_ESCAPE)) {
            if (window.isFullscreen()) {
                window.setFullscreen(false);
            } else {
                app().quit();
            }
        }
        const bool developer = !launch_.game.has_value();
        if (developer && (input.pressed(SDL_SCANCODE_R) || input.pressed(SDL_GAMEPAD_BUTTON_START))) {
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
            const std::filesystem::path root =
                launch_.projectRoot.empty() ? izi::project::findRoot(scenePath_) : launch_.projectRoot;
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
        app().window().setTitle(launch_.game ? launch_.game->name : "IziEngine — " + scene_.name());
        izi::log::info("Cena '{}' carregada: {} entidades", scene_.name(), scene_.entityCount());
    }

    Launch launch_;
    std::filesystem::path scenePath_;
    izi::Scene scene_;
    std::unique_ptr<izi::SceneRenderer> renderer_;
    std::unique_ptr<izi::RenderTarget> target_;
    std::unique_ptr<izi::SceneAudio> audio_;
};

izi::AppConfig appConfig(const Launch& launch) {
    izi::AppConfig config{.title = "IziEngine"};
    if (launch.game) {
        config.title = launch.game->name;
        config.width = launch.game->width;
        config.height = launch.game->height;
        config.fullscreen = launch.game->fullscreen;
        config.vsync = launch.game->vsync;
    }
    return config;
}

class PlayerApp final : public izi::Application {
public:
    explicit PlayerApp(Launch launch) : Application(appConfig(launch)), launch_(std::move(launch)) {}

protected:
    void onInit() override { emplaceLayer<GameLayer>(launch_); }

private:
    Launch launch_;
};

// Jogo exportado: jogo.json ao lado do executável, conteúdo em jogo/.
std::optional<Launch> exportedGame() {
    const char* base = SDL_GetBasePath();
    if (!base) {
        return std::nullopt;
    }
    const std::filesystem::path folder(reinterpret_cast<const char8_t*>(base));
    const auto text = izi::SceneSerializer::loadText(folder / izi::GameManifest::kFileName);
    if (!text) {
        return std::nullopt;
    }
    std::string error;
    auto manifest = izi::parseGameManifest(*text, &error);
    if (!manifest) {
        izi::log::error("{}", error);
        return std::nullopt;
    }
    Launch launch;
    launch.projectRoot = folder / izi::GameManifest::kContentFolder;
    launch.scenePath =
        launch.projectRoot / std::filesystem::path(reinterpret_cast<const char8_t*>(manifest->startScene.c_str()));
    launch.game = std::move(manifest);
    return launch;
}

} // namespace

int main(int argc, char** argv) {
    Launch launch;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            SDL_Log("Uso: iziengine-player [cena.izscene]");
            return 0;
        }
        launch.scenePath = argv[i];
    }
    if (launch.scenePath.empty()) {
        if (auto game = exportedGame()) {
            launch = std::move(*game);
        }
    }
    PlayerApp app(std::move(launch));
    return app.run();
}
