// Entrada com controle: usa um controle virtual do SDL (não precisa de hardware nem janela).
#include "izi/app/Input.h"

#include <SDL3/SDL.h>
#include <doctest/doctest.h>

using namespace izi;

namespace {

struct VirtualGamepad {
    SDL_JoystickID id = 0;
    SDL_Joystick* joystick = nullptr;

    VirtualGamepad() {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Controle de teste";
        id = SDL_AttachVirtualJoystick(&desc);
        joystick = id ? SDL_OpenJoystick(id) : nullptr;
    }
    ~VirtualGamepad() {
        if (joystick) {
            SDL_CloseJoystick(joystick);
        }
        if (id) {
            SDL_DetachVirtualJoystick(id);
        }
    }
};

// Entrega à Input os eventos que o SDL gerou.
void pump(Input& input) {
    SDL_UpdateJoysticks();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        input.handleEvent(event);
    }
}

} // namespace

TEST_CASE("controle: analógico com zona morta, direcional e pulo") {
    if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS)) {
        MESSAGE("SDL sem suporte a controles aqui: ", SDL_GetError());
        return;
    }
    {
        Input input;
        VirtualGamepad pad;
        REQUIRE(pad.joystick != nullptr);
        pump(input);
        REQUIRE(input.hasGamepad());
        CHECK(input.gamepadName() == "Controle de teste");

        // Dentro da zona morta: parado.
        SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFTX, 3000);
        input.beginFrame();
        pump(input);
        CHECK(input.playerInput().moveX == 0.0f);

        // Analógico todo para a esquerda: velocidade cheia.
        SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFTX, -32768);
        input.beginFrame();
        pump(input);
        CHECK(input.playerInput().moveX == doctest::Approx(-1.0f));

        // Meio curso: proporcional (reescalado depois da zona morta).
        SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFTX, 19660); // ~0.6
        input.beginFrame();
        pump(input);
        CHECK(input.playerInput().moveX == doctest::Approx(0.5f).epsilon(0.02));

        // Direcional vence o analógico.
        SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_DPAD_LEFT, true);
        input.beginFrame();
        pump(input);
        CHECK(input.playerInput().moveX == -1.0f);

        // Pulo: "pressed" só no primeiro quadro, "held" enquanto segura.
        SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true);
        input.beginFrame();
        pump(input);
        CHECK(input.playerInput().jumpPressed);
        CHECK(input.playerInput().jumpHeld);
        input.beginFrame();
        pump(input);
        CHECK_FALSE(input.playerInput().jumpPressed);
        CHECK(input.playerInput().jumpHeld);
    }
    // Controle removido: a Input esquece dele.
    {
        Input input;
        {
            VirtualGamepad pad;
            pump(input);
            CHECK(input.hasGamepad());
        }
        pump(input);
        CHECK_FALSE(input.hasGamepad());
    }
    SDL_Quit();
}

TEST_CASE("teclado: toque rápido no mesmo quadro não se perde") {
    Input input;
    const auto key = [&](SDL_Scancode code, bool down, bool repeat = false) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = code;
        event.key.down = down;
        event.key.repeat = repeat;
        input.handleEvent(event);
    };

    // Apertou e soltou antes do quadro seguinte (quadro lento, tecla rápida).
    input.beginFrame();
    key(SDL_SCANCODE_ESCAPE, true);
    key(SDL_SCANCODE_ESCAPE, false);
    CHECK(input.pressed(SDL_SCANCODE_ESCAPE));
    CHECK(input.released(SDL_SCANCODE_ESCAPE));
    CHECK_FALSE(input.down(SDL_SCANCODE_ESCAPE));

    // Vale só por um quadro.
    input.beginFrame();
    CHECK_FALSE(input.pressed(SDL_SCANCODE_ESCAPE));

    // Segurar: a repetição automática do sistema não conta como novo aperto.
    input.beginFrame();
    key(SDL_SCANCODE_SPACE, true);
    CHECK(input.pressed(SDL_SCANCODE_SPACE));
    input.beginFrame();
    key(SDL_SCANCODE_SPACE, true, true);
    CHECK(input.down(SDL_SCANCODE_SPACE));
    CHECK_FALSE(input.pressed(SDL_SCANCODE_SPACE));
    CHECK(input.playerInput().jumpHeld);
}

TEST_CASE("ações: mapa trocado, ligações, nomes e captura de tecla") {
    Input input;
    const auto key = [&](SDL_Scancode code, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = code;
        event.key.down = down;
        input.handleEvent(event);
    };
    InputMap map = InputMap::defaults();
    map.find("pular")->bindings = {"tecla:K"};
    map.actions.push_back({"correr", "Correr", {"tecla:Left Shift", "eixo:righttrigger+"}});
    input.setMap(map);

    // Espaço não pula mais; K pula.
    input.beginFrame();
    key(SDL_SCANCODE_SPACE, true);
    CHECK_FALSE(input.playerInput().jumpPressed);
    input.beginFrame();
    key(SDL_SCANCODE_SPACE, false);
    key(SDL_SCANCODE_K, true);
    PlayerInput state = input.playerInput();
    CHECK(state.jumpPressed);
    CHECK(state.action("pular")->pressed);

    // Ação nova: segurar, soltar.
    input.beginFrame();
    key(SDL_SCANCODE_LSHIFT, true);
    state = input.playerInput();
    REQUIRE(state.action("correr"));
    CHECK(state.action("correr")->pressed);
    CHECK(state.action("correr")->held);
    CHECK(state.action("correr")->value == 1.0f);
    input.beginFrame();
    key(SDL_SCANCODE_LSHIFT, false);
    state = input.playerInput();
    CHECK(state.action("correr")->released);
    CHECK_FALSE(state.action("correr")->held);

    // Captura para a tela de controles: Esc não conta.
    input.beginFrame();
    key(SDL_SCANCODE_ESCAPE, true);
    CHECK_FALSE(input.capturedBinding().has_value());
    input.beginFrame();
    key(SDL_SCANCODE_J, true);
    CHECK(input.capturedBinding() == "tecla:J");

    CHECK(Input::isValidBinding("tecla:Left Shift"));
    CHECK(Input::isValidBinding("botao:a"));
    CHECK(Input::isValidBinding("eixo:lefty-"));
    CHECK_FALSE(Input::isValidBinding("eixo:lefty"));
    CHECK_FALSE(Input::isValidBinding("tecla:NãoExiste"));
    CHECK_FALSE(Input::isValidBinding("mouse:1"));
    CHECK(Input::bindingLabel("tecla:Space") == "Espaço");
    CHECK(Input::bindingLabel("botao:a") == "A / Cruz");
    CHECK(Input::bindingLabel("eixo:lefty-") == "Analógico esq. cima");
    CHECK(Input::isGamepadBinding("eixo:lefty-"));
    CHECK_FALSE(Input::isGamepadBinding("tecla:K"));
}

TEST_CASE("ações: gatilho analógico vira ação com valor e borda") {
    if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS)) {
        MESSAGE("SDL sem suporte a controles aqui: ", SDL_GetError());
        return;
    }
    {
        Input input;
        InputMap map = InputMap::defaults();
        map.actions.push_back({"acelerar", "Acelerar", {"eixo:righttrigger+"}});
        input.setMap(map);
        VirtualGamepad pad;
        REQUIRE(pad.joystick != nullptr);
        pump(input);

        // Gatilho no joystick virtual vai de -32768 (solto) a 32767: -16384 é ~1/4 do curso.
        SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -16384);
        input.beginFrame();
        pump(input);
        PlayerInput state = input.playerInput();
        CHECK(state.action("acelerar")->value == doctest::Approx(0.25f).epsilon(0.05));
        CHECK_FALSE(state.action("acelerar")->held);

        SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
        input.beginFrame();
        pump(input);
        state = input.playerInput();
        CHECK(state.action("acelerar")->pressed);
        CHECK(state.action("acelerar")->held);
        CHECK(input.capturedBinding() == "eixo:righttrigger+");

        input.beginFrame();
        pump(input);
        CHECK_FALSE(input.playerInput().action("acelerar")->pressed);

        // Botão capturado pelo nome do SDL.
        SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_EAST, true);
        input.beginFrame();
        pump(input);
        CHECK(input.capturedBinding() == "botao:b");
    }
    SDL_Quit();
}
