#include "GameplayAutotest.h"

#include "Editor.h"
#include "panels/Panels.h"

#include <izi/app/Application.h>
#include <izi/core/Log.h>
#include <izi/gameplay/GameWorld.h>
#include <izi/scene/SceneSerializer.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>

namespace izi::editor {

namespace gp = gameplay;

int& autotestExitCode() {
    static int code = 0;
    return code;
}

namespace {

ImGuiWindow* findWindow(gp::Window window) { return ImGui::FindWindowByName(gp::windowInfo(window).title); }

bool windowVisible(gp::Window window) {
    const ImGuiWindow* w = findWindow(window);
    return w && w->WasActive;
}

// A janela que tem o foco agora (a raiz, para janelas encaixadas).
std::string focusedTitle() {
    const ImGuiWindow* w = ImGui::GetCurrentContext()->NavWindow;
    return w && w->RootWindow ? w->RootWindow->Name : "";
}

bool listed(Scene& scene, const std::string& name) {
    const auto rows = gp::listActors(scene);
    return std::any_of(rows.begin(), rows.end(), [&](const gp::ActorRow& r) { return r.name == name; });
}

} // namespace

GameplayAutotest::GameplayAutotest(Editor& editor, GameplayWindows& windows, Application& app)
    : editor_(editor), windows_(windows), app_(app) {
    build();
    if (const char* delay = std::getenv("IZI_AUTOTEST_DELAY")) {
        delay_ = std::max(0.0, std::atof(delay) / 1000.0);
    }
    log::info("Autoteste das janelas de gameplay: {} passos", steps_.size());
}

GameplayAutotest::~GameplayAutotest() = default;

void GameplayAutotest::check(bool condition, const std::string& what) {
    ++checks_;
    if (!condition) {
        failures_.push_back(current_ + ": " + what);
        log::error("[autoteste] FALHOU em \"{}\": {}", current_, what);
    }
}

void GameplayAutotest::build() {
    auto& ed = editor_;
    // Guardados entre passos (só UUIDs, como as janelas).
    struct Shared {
        UUID player = UUID::null();
        UUID actor = UUID::null();
        float runSpeed = 0.0f;
        std::filesystem::path file;
    };
    auto shared = std::make_shared<Shared>();
    auto discardPending = [&ed] {
        if (ed.pendingAction() != Editor::PendingAction::None) {
            ed.resolvePending(Editor::PendingChoice::Discard);
        }
    };

    steps_.push_back({"cena vazia", [&ed, discardPending] {
                          ed.newScene(false);
                          discardPending();
                      }});
    steps_.push_back({"abrir as seis janelas pelo registro", [&ed] {
                          for (const gp::WindowInfo& info : gp::windows()) {
                              ed.openGameplayWindow(info.id);
                          }
                      }});
    steps_.push_back({"janelas abertas, desenhadas e encaixadas", [this] {
                          for (const gp::WindowInfo& info : gp::windows()) {
                              check(windows_.isOpen(info.id), std::string("aberta: ") + info.title);
                              check(windowVisible(info.id), std::string("desenhada: ") + info.title);
                              const ImGuiWindow* w = findWindow(info.id);
                              check(w && w->DockId != 0, std::string("no docking: ") + info.title);
                          }
                      }});
    steps_.push_back({"criar PlayerCharacter pelo menu Gameplay", [this, &ed, shared] {
                          const bool wasDirty = ed.isDirty();
                          Entity created = ed.createGameplay(gp::Preset::PlayerCharacter);
                          check(static_cast<bool>(created), "criado");
                          check(ed.selected() == created, "selecionado");
                          check(ed.isDirty() || wasDirty, "cena marcada como alterada");
                          check(created && gp::categoryOf(ed.scene(), created.handle()) == gp::Category::PlayerCharacter,
                                "é PlayerCharacter");
                          check(created && ed.scene().childrenOf(created.handle()).size() == 1, "corpo provisório");
                          shared->player = created ? created.id() : UUID::null();
                      }});
    steps_.push_back({"Editor de PlayerCharacter abriu com foco no criado", [this, &ed] {
                          check(windowVisible(gp::Window::PlayerCharacterEditor), "janela visível");
                          check(focusedTitle() == gp::windowInfo(gp::Window::PlayerCharacterEditor).title,
                                "com foco (foco em \"" + focusedTitle() + "\")");
                          check(listed(ed.scene(), "Personagem do jogador"), "aparece na lista de Actors");
                      }});
    steps_.push_back({"editar movimento chega ao objeto e desfaz", [this, &ed, shared] {
                          Entity player = ed.scene().findById(shared->player);
                          check(static_cast<bool>(player), "existe");
                          if (!player) {
                              return;
                          }
                          const float before = player.get<CharacterControllerComponent>().runSpeed;
                          ed.execute("Ajustar movimento",
                                     [&] { player.get<CharacterControllerComponent>().runSpeed = before + 2.5f; });
                          shared->runSpeed = before + 2.5f;
                          check(player.get<CharacterControllerComponent>().runSpeed == before + 2.5f, "valor novo");
                          const auto changed = gp::changedFromType(ed.scene(), player, ed.typeDefaults());
                          check(std::find(changed.begin(), changed.end(), "characterController.runSpeed") != changed.end(),
                                "marcado como diferente do padrão");
                          ed.undo();
                          player = ed.scene().findById(shared->player); // desfazer recria a cena
                          check(player && player.get<CharacterControllerComponent>().runSpeed == before, "desfeito");
                          ed.redo();
                          player = ed.scene().findById(shared->player);
                          check(player && player.get<CharacterControllerComponent>().runSpeed == before + 2.5f, "refeito");
                      }});
    steps_.push_back({"abrir abas pedidas por seção (Personagem → Colisão)", [&ed] {
                          ed.openGameplayWindow(gp::Window::CharacterEditor, 1);
                      }});
    steps_.push_back({"Editor de Character visível", [this] {
                          check(windowVisible(gp::Window::CharacterEditor), "visível");
                      }});
    steps_.push_back({"criar Actor, Início e Controlador", [this, &ed, shared] {
                          Entity actor = ed.createGameplay(gp::Preset::Actor);
                          check(static_cast<bool>(actor) && ed.selected() == actor, "Actor criado e selecionado");
                          shared->actor = actor ? actor.id() : UUID::null();
                          check(static_cast<bool>(ed.createGameplay(gp::Preset::PlayerStart)), "Início criado");
                          Entity pc = ed.createGameplay(gp::Preset::PlayerController);
                          check(static_cast<bool>(pc), "Controlador criado");
                          ed.select(ed.scene().findById(shared->actor));
                      }});
    steps_.push_back({"renomear aparece nas janelas", [this, &ed, shared] {
                          Entity actor = ed.scene().findById(shared->actor);
                          check(static_cast<bool>(actor), "Actor existe");
                          if (actor) {
                              ed.execute("Renomear", [&] { actor.name() = "Alavanca mestra"; });
                          }
                      }});
    steps_.push_back({"lista atualizada depois de renomear", [this, &ed] {
                          check(listed(ed.scene(), "Alavanca mestra"), "nome novo na lista");
                          check(!listed(ed.scene(), "Actor"), "nome antigo sumiu");
                      }});
    steps_.push_back({"apagar o Actor aberto no editor", [&ed, shared] {
                          ed.select(ed.scene().findById(shared->actor));
                          ed.deleteSelected();
                      }});
    steps_.push_back({"janelas continuam de pé sem o Actor", [this, &ed, shared] {
                          check(!ed.scene().findById(shared->actor), "apagado");
                          check(!listed(ed.scene(), "Alavanca mestra"), "sumiu da lista");
                          for (const gp::WindowInfo& info : gp::windows()) {
                              check(windowVisible(info.id), std::string("ainda desenhada: ") + info.title);
                          }
                      }});
    steps_.push_back({"GameMode: verificação sem erros", [this, &ed] {
                          const auto issues = gp::validateGameMode(ed.scene());
                          for (const gp::Issue& issue : issues) {
                              check(issue.severity != gp::Severity::Error, "erro inesperado: " + issue.message);
                          }
                          const gp::StartPreview preview = gp::previewGameStart(ed.scene(), ed.scene().fileLoader());
                          check(preview.ok && !preview.pawn.isNull(), "simulação acha o jogador");
                      }});
    steps_.push_back({"salvar e reabrir", [this, &ed, shared, discardPending] {
                          shared->file = std::filesystem::temp_directory_path() / "izi_autoteste_gameplay.izscene";
                          std::string error;
                          check(SceneSerializer::save(ed.scene(), shared->file, &error), "salvou: " + error);
                          ed.openScenePath(shared->file);
                          discardPending();
                      }});
    steps_.push_back({"reaberta com os ajustes", [this, &ed, shared] {
                          Entity player = ed.scene().findById(shared->player);
                          check(static_cast<bool>(player), "jogador reaberto");
                          check(player && player.get<CharacterControllerComponent>().runSpeed == shared->runSpeed,
                                "velocidade salva");
                          check(!gp::listControllers(ed.scene()).empty(), "controlador salvo");
                          if (player) {
                              ed.select(player);
                          }
                          ed.openGameplayWindow(gp::Window::ControllerEditor);
                      }});
    steps_.push_back({"jogar", [&ed] { ed.play(); }, 20});
    steps_.push_back({"no jogo o controlador possui o jogador", [this, &ed, shared] {
                          const GameWorld* world = ed.scene().world();
                          check(world != nullptr, "mundo do jogo");
                          check(world && world->playerPawn() && world->playerPawn().id() == shared->player,
                                "jogador possuído");
                          const auto rows = gp::listControllers(ed.scene());
                          check(!rows.empty() && rows.front().runtimePawn == shared->player, "Controllers mostra a posse");
                      }});
    steps_.push_back({"parar", [&ed] { ed.stop(); }});
    steps_.push_back({"fechar a cena (nova vazia)", [this, &ed, discardPending] {
                          check(ed.isEditing(), "voltou à edição");
                          ed.newScene(false);
                          discardPending();
                      }});
    steps_.push_back({"nada da cena anterior sobrou", [this, &ed, shared] {
                          check(!ed.scene().findById(shared->player), "jogador anterior não existe");
                          check(gp::listActors(ed.scene()).empty(), "lista vazia");
                          for (const gp::WindowInfo& info : gp::windows()) {
                              check(windowVisible(info.id), std::string("desenhada com a cena vazia: ") + info.title);
                          }
                          std::error_code ec;
                          std::filesystem::remove(shared->file, ec);
                      }});

    // Passeio pela cena de demonstração: cada janela com dados de verdade (e capturas de
    // tela, com IZI_AUTOTEST_DELAY).
    steps_.push_back({"demo: abrir a cena de demonstração", [&ed, discardPending] {
                          ed.newScene(true);
                          discardPending();
                      }});
    steps_.push_back({"demo: converter o Jogador antigo pela Verificação do GameMode", [this, &ed] {
                          const auto issues = gp::validateGameMode(ed.scene());
                          const auto it = std::find_if(issues.begin(), issues.end(), [](const gp::Issue& i) {
                              return i.fix == gp::Fix::ConvertLegacyPlayer;
                          });
                          check(it != issues.end(), "a verificação oferece converter");
                          if (it != issues.end()) {
                              const gp::Issue issue = *it;
                              bool changed = false;
                              ed.execute(issue.fixLabel, [&] { changed = gp::applyFix(ed.scene(), issue, ed.spawnPoint()); });
                              check(changed, "convertido");
                          }
                      }});
    auto player = [&ed]() -> Entity {
        for (auto [handle, pawn] : ed.scene().registry().view<PawnComponent>().each()) {
            if (pawn.autoPossess == AutoPossess::Player) {
                return ed.scene().wrap(handle);
            }
        }
        return {};
    };
    const auto show = [this, &ed, player](const char* name, gp::Window window, int section, bool selectPlayer) {
        steps_.push_back({std::string("mostrar ") + name, [this, &ed, player, window, section, selectPlayer] {
                              if (selectPlayer) {
                                  const Entity p = player();
                                  check(static_cast<bool>(p), "a demonstração tem um jogador");
                                  if (p) {
                                      ed.select(p);
                                  }
                              }
                              ed.openGameplayWindow(window, section);
                          }});
        steps_.push_back({std::string("conferir ") + name, [this, window] {
                              check(windowVisible(window), std::string("visível: ") + gp::windowInfo(window).title);
                          }});
    };
    show("jogador-posse", gp::Window::PlayerCharacterEditor, 0, true);
    show("jogador-controles", gp::Window::PlayerCharacterEditor, 1, true);
    show("jogador-movimento", gp::Window::PlayerCharacterEditor, 2, true);
    show("jogador-previa", gp::Window::PlayerCharacterEditor, 6, true);
    show("character-colisao", gp::Window::CharacterEditor, 1, true);
    show("character-malha", gp::Window::CharacterEditor, 2, true);
    show("actor-geral", gp::Window::ActorEditor, 0, true);
    show("actor-componentes", gp::Window::ActorEditor, 1, true);
    show("actor-eventos", gp::Window::ActorEditor, 2, true);
    show("actors", gp::Window::ActorManager, -1, false);
    show("controllers", gp::Window::ControllerEditor, -1, false);
    show("gamemode-regras", gp::Window::GameMode, 0, false);
    show("gamemode-inicios", gp::Window::GameMode, 1, false);
    show("gamemode-verificacao", gp::Window::GameMode, 2, false);
}

void GameplayAutotest::update() {
    if (wait_ > 0 || ImGui::GetTime() - stepStart_ < delay_) {
        wait_ = std::max(0, wait_ - 1);
        return;
    }
    stepStart_ = ImGui::GetTime();
    if (next_ < steps_.size()) {
        Step& step = steps_[next_++];
        current_ = step.name;
        log::info("[autoteste] {}", step.name);
        step.run();
        wait_ = step.waitFrames;
        return;
    }
    if (failures_.empty()) {
        log::info("[autoteste] OK: {} passos, {} verificações", steps_.size(), checks_);
        autotestExitCode() = 0;
    } else {
        log::error("[autoteste] {} de {} verificações falharam", failures_.size(), checks_);
        autotestExitCode() = 1;
    }
    next_ = steps_.size() + 1;
    wait_ = 1 << 30;
    app_.quit();
}

} // namespace izi::editor
