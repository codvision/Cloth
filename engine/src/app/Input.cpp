#include "izi/app/Input.h"

#include "izi/core/Log.h"

#include <SDL3/SDL_events.h>

#include <algorithm>
#include <cmath>

namespace izi {

namespace {

// Zona morta radial-simples por eixo, reescalada para o curso continuar indo de 0 a 1.
float applyDeadZone(float value, float deadZone) {
    const float magnitude = std::abs(value);
    if (magnitude <= deadZone) {
        return 0.0f;
    }
    return std::copysign(std::min((magnitude - deadZone) / (1.0f - deadZone), 1.0f), value);
}

} // namespace

Input::~Input() {
    closeGamepads();
}

void Input::closeGamepads() {
    for (Pad& pad : pads_) {
        if (pad.gamepad) {
            SDL_CloseGamepad(pad.gamepad);
        }
    }
    pads_.clear();
}

void Input::beginFrame() {
    pressedKeys_.fill(false);
    releasedKeys_.fill(false);
    for (Pad& pad : pads_) {
        pad.pressed.fill(false);
    }
}

Input::Pad* Input::findPad(SDL_JoystickID id) {
    const auto it = std::find_if(pads_.begin(), pads_.end(), [id](const Pad& p) { return p.id == id; });
    return it == pads_.end() ? nullptr : &*it;
}

void Input::handleEvent(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode < SDL_SCANCODE_COUNT && !event.key.repeat) {
            current_[event.key.scancode] = event.key.down;
            (event.key.down ? pressedKeys_ : releasedKeys_)[event.key.scancode] = true;
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        current_.fill(false); // evita teclas "presas" ao trocar de janela
        for (Pad& pad : pads_) {
            pad.current.fill(false);
            pad.axes.fill(0.0f);
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!findPad(event.gdevice.which)) {
            if (SDL_Gamepad* gamepad = SDL_OpenGamepad(event.gdevice.which)) {
                Pad pad;
                pad.id = event.gdevice.which;
                pad.gamepad = gamepad;
                pads_.push_back(pad);
                const char* name = SDL_GetGamepadName(gamepad);
                log::info("Controle conectado: {}", name ? name : "sem nome");
            } else {
                log::warn("Não foi possível abrir o controle: {}", SDL_GetError());
            }
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (Pad* pad = findPad(event.gdevice.which)) {
            SDL_CloseGamepad(pad->gamepad);
            std::erase_if(pads_, [id = event.gdevice.which](const Pad& p) { return p.id == id; });
            log::info("Controle desconectado");
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (Pad* pad = findPad(event.gbutton.which); pad && event.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            pad->current[event.gbutton.button] = event.gbutton.down;
            if (event.gbutton.down) {
                pad->pressed[event.gbutton.button] = true;
            }
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (Pad* pad = findPad(event.gaxis.which); pad && event.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) {
            pad->axes[event.gaxis.axis] = static_cast<float>(event.gaxis.value) / 32767.0f;
        }
        break;
    default:
        break;
    }
}

std::string Input::gamepadName() const {
    if (pads_.empty()) {
        return {};
    }
    const char* name = SDL_GetGamepadName(pads_.front().gamepad);
    return name ? name : "Controle";
}

bool Input::down(GamepadButton button) const {
    return std::any_of(pads_.begin(), pads_.end(), [button](const Pad& p) { return p.current[button]; });
}

bool Input::pressed(GamepadButton button) const {
    return std::any_of(pads_.begin(), pads_.end(),
                       [button](const Pad& p) { return p.pressed[button]; });
}

float Input::axis(GamepadAxis axis) const {
    float best = 0.0f;
    for (const Pad& pad : pads_) {
        const float value = std::clamp(pad.axes[axis], -1.0f, 1.0f);
        if (std::abs(value) > std::abs(best)) {
            best = value;
        }
    }
    const bool trigger = axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    return trigger ? std::max(best, 0.0f) : applyDeadZone(best, kStickDeadZone);
}

PlayerInput Input::playerInput() const {
    PlayerInput input;
    const bool right = down(SDL_SCANCODE_D) || down(SDL_SCANCODE_RIGHT) ||
                       down(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    const bool left = down(SDL_SCANCODE_A) || down(SDL_SCANCODE_LEFT) ||
                      down(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    const float digital = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);
    // Digital tem prioridade; sem ele, vale o analógico (velocidade proporcional).
    input.moveX = digital != 0.0f ? digital : axis(SDL_GAMEPAD_AXIS_LEFTX);

    const bool downward = down(SDL_SCANCODE_S) || down(SDL_SCANCODE_DOWN) ||
                       down(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    const bool up = down(SDL_GAMEPAD_BUTTON_DPAD_UP);
    const float vertical = (up ? 1.0f : 0.0f) - (downward ? 1.0f : 0.0f);
    // No SDL, o eixo Y do analógico cresce para baixo.
    input.moveY = vertical != 0.0f ? vertical : -axis(SDL_GAMEPAD_AXIS_LEFTY);

    input.actionPressed = pressed(SDL_SCANCODE_E) || pressed(SDL_GAMEPAD_BUTTON_WEST);
    input.actionHeld = down(SDL_SCANCODE_E) || down(SDL_GAMEPAD_BUTTON_WEST);

    input.jumpPressed = pressed(SDL_SCANCODE_SPACE) || pressed(SDL_SCANCODE_W) ||
                        pressed(SDL_SCANCODE_UP) || pressed(SDL_GAMEPAD_BUTTON_SOUTH);
    input.jumpHeld = down(SDL_SCANCODE_SPACE) || down(SDL_SCANCODE_W) || down(SDL_SCANCODE_UP) ||
                     down(SDL_GAMEPAD_BUTTON_SOUTH);
    return input;
}

} // namespace izi
