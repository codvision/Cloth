#pragma once

#include "izi/scene/InputMap.h"
#include "izi/scene/PlayerInput.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

union SDL_Event;

namespace izi {

using Key = SDL_Scancode;
using GamepadButton = SDL_GamepadButton;
using GamepadAxis = SDL_GamepadAxis;

// Estado do teclado e dos controles. pressed/released valem por um quadro e vêm dos
// eventos: um toque rápido (apertar e soltar no mesmo quadro) não se perde.
// Vários controles podem estar ligados ao mesmo tempo: as consultas de controle respondem
// por qualquer um deles (bom para um jogo de um jogador).
class Input {
public:
    Input() = default;
    ~Input();
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;

    void beginFrame();
    void handleEvent(const SDL_Event& event);
    void closeGamepads(); // antes de SDL_Quit

    // ---- Teclado
    bool down(Key key) const { return current_[key]; }
    bool pressed(Key key) const { return pressedKeys_[key]; }
    bool released(Key key) const { return releasedKeys_[key]; }

    // ---- Controles
    bool hasGamepad() const { return !pads_.empty(); }
    std::string gamepadName() const; // do primeiro controle ligado
    bool down(GamepadButton button) const;
    bool pressed(GamepadButton button) const;
    // -1..1 com zona morta já aplicada (gatilhos: 0..1).
    float axis(GamepadAxis axis) const;

    static constexpr float kStickDeadZone = 0.2f;

    // ---- Ações (mapa de controles do projeto, com as trocas do jogador)
    void setMap(InputMap map) { map_ = std::move(map); }
    const InputMap& map() const { return map_; }
    // Todas as ações do mapa neste quadro, mais os campos do personagem (andar, pular, ação).
    // Andar: teclas e direcional têm prioridade; sem eles, vale o analógico (proporcional).
    PlayerInput playerInput() const;
    // Para telas de "aperte a tecla": a primeira tecla, botão ou eixo acionado neste quadro,
    // no formato das ligações ("tecla:Space", "botao:a", "eixo:leftx+"). Esc não conta.
    std::optional<std::string> capturedBinding() const;

    // Valor de uma ligação agora: 0..1 (nullopt se a ligação for inválida).
    std::optional<float> bindingValue(std::string_view binding) const;
    // Nome legível em português ("Espaço", "Seta esquerda", "A (baixo)", "Analógico esq. cima").
    static std::string bindingLabel(std::string_view binding);
    static bool isGamepadBinding(std::string_view binding);
    static bool isValidBinding(std::string_view binding);

    static constexpr float kActionThreshold = 0.5f; // a partir daqui a ação está "acionada"

private:
    struct Pad {
        SDL_JoystickID id = 0;
        SDL_Gamepad* gamepad = nullptr;
        std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> current{};
        std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> pressed{};
        std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> released{};
        std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes{};
    };
    Pad* findPad(SDL_JoystickID id);

    std::array<bool, SDL_SCANCODE_COUNT> current_{};
    std::array<bool, SDL_SCANCODE_COUNT> pressedKeys_{};
    std::array<bool, SDL_SCANCODE_COUNT> releasedKeys_{};
    std::vector<Pad> pads_;
    std::array<float, SDL_GAMEPAD_AXIS_COUNT> previousAxes_{}; // do quadro anterior (para "pressed")
    InputMap map_ = InputMap::defaults();

    struct Edge {
        float value = 0.0f;
        bool digital = false; // tecla ou botão (não analógico)
        bool pressed = false;
        bool released = false;
    };
    Edge evaluate(std::string_view binding) const;
    bool released(GamepadButton button) const;
};

} // namespace izi
