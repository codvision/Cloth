#include "izi/app/Input.h"

#include "izi/core/Log.h"

#include <SDL3/SDL_events.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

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
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a) {
        previousAxes_[static_cast<std::size_t>(a)] = axis(static_cast<GamepadAxis>(a));
    }
    for (Pad& pad : pads_) {
        pad.pressed.fill(false);
        pad.released.fill(false);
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
            (event.gbutton.down ? pad->pressed : pad->released)[event.gbutton.button] = true;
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

bool Input::released(GamepadButton button) const {
    return std::any_of(pads_.begin(), pads_.end(),
                       [button](const Pad& p) { return p.released[button]; });
}

namespace {

constexpr std::string_view kKeyPrefix = "tecla:";
constexpr std::string_view kButtonPrefix = "botao:";
constexpr std::string_view kAxisPrefix = "eixo:";

struct ParsedBinding {
    enum class Kind { Key, Button, Axis } kind = Kind::Key;
    SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
    SDL_GamepadButton button = SDL_GAMEPAD_BUTTON_INVALID;
    SDL_GamepadAxis axis = SDL_GAMEPAD_AXIS_INVALID;
    bool positive = true;
};

std::optional<ParsedBinding> parse(std::string_view binding) {
    ParsedBinding parsed;
    if (binding.starts_with(kKeyPrefix)) {
        const std::string name(binding.substr(kKeyPrefix.size()));
        parsed.key = SDL_GetScancodeFromName(name.c_str());
        if (parsed.key == SDL_SCANCODE_UNKNOWN) {
            return std::nullopt;
        }
        return parsed;
    }
    if (binding.starts_with(kButtonPrefix)) {
        const std::string name(binding.substr(kButtonPrefix.size()));
        parsed.kind = ParsedBinding::Kind::Button;
        parsed.button = SDL_GetGamepadButtonFromString(name.c_str());
        if (parsed.button == SDL_GAMEPAD_BUTTON_INVALID) {
            return std::nullopt;
        }
        return parsed;
    }
    if (binding.starts_with(kAxisPrefix) && binding.size() > kAxisPrefix.size() + 1) {
        const char sign = binding.back();
        if (sign != '+' && sign != '-') {
            return std::nullopt;
        }
        const std::string name(binding.substr(kAxisPrefix.size(), binding.size() - kAxisPrefix.size() - 1));
        parsed.kind = ParsedBinding::Kind::Axis;
        parsed.axis = SDL_GetGamepadAxisFromString(name.c_str());
        parsed.positive = sign == '+';
        if (parsed.axis == SDL_GAMEPAD_AXIS_INVALID) {
            return std::nullopt;
        }
        return parsed;
    }
    return std::nullopt;
}

} // namespace

Input::Edge Input::evaluate(std::string_view binding) const {
    Edge edge;
    const auto parsed = parse(binding);
    if (!parsed) {
        return edge;
    }
    switch (parsed->kind) {
    case ParsedBinding::Kind::Key:
        edge.digital = true;
        edge.value = down(parsed->key) ? 1.0f : 0.0f;
        edge.pressed = pressed(parsed->key);
        edge.released = released(parsed->key);
        break;
    case ParsedBinding::Kind::Button:
        edge.digital = true;
        edge.value = down(parsed->button) ? 1.0f : 0.0f;
        edge.pressed = pressed(parsed->button);
        edge.released = released(parsed->button);
        break;
    case ParsedBinding::Kind::Axis: {
        const auto half = [&](float v) { return std::max(parsed->positive ? v : -v, 0.0f); };
        edge.value = half(axis(parsed->axis));
        const float before = half(previousAxes_[static_cast<std::size_t>(parsed->axis)]);
        edge.pressed = before < kActionThreshold && edge.value >= kActionThreshold;
        edge.released = before >= kActionThreshold && edge.value < kActionThreshold;
        break;
    }
    }
    return edge;
}

std::optional<float> Input::bindingValue(std::string_view binding) const {
    if (!parse(binding)) {
        return std::nullopt;
    }
    return evaluate(binding).value;
}

PlayerInput Input::playerInput() const {
    PlayerInput input;
    // Por ação: valor das teclas/botões e dos analógicos em separado (para a prioridade ao andar).
    struct Totals {
        float digital = 0.0f;
        float analog = 0.0f;
    };
    std::vector<Totals> totals;
    input.actions.reserve(map_.actions.size());
    totals.reserve(map_.actions.size());
    for (const InputAction& action : map_.actions) {
        ActionState state;
        state.name = action.name;
        Totals total;
        bool anyReleased = false;
        for (const std::string& binding : action.bindings) {
            const Edge edge = evaluate(binding);
            float& slot = edge.digital ? total.digital : total.analog;
            slot = std::max(slot, edge.value);
            state.pressed = state.pressed || edge.pressed;
            anyReleased = anyReleased || edge.released;
        }
        state.value = std::max(total.digital, total.analog);
        state.held = state.value >= kActionThreshold;
        state.released = anyReleased && !state.held;
        input.actions.push_back(std::move(state));
        totals.push_back(total);
    }
    const auto totalOf = [&](std::string_view name) {
        for (std::size_t i = 0; i < map_.actions.size(); ++i) {
            if (map_.actions[i].name == name) {
                return totals[i];
            }
        }
        return Totals{};
    };
    const auto move = [&](std::string_view positive, std::string_view negative) {
        const Totals plus = totalOf(positive);
        const Totals minus = totalOf(negative);
        const float digital = plus.digital - minus.digital;
        if (plus.digital > 0.0f || minus.digital > 0.0f) {
            return std::clamp(digital, -1.0f, 1.0f);
        }
        return std::clamp(plus.analog - minus.analog, -1.0f, 1.0f);
    };
    input.moveX = move(InputMap::kRight, InputMap::kLeft);
    input.moveY = move(InputMap::kForward, InputMap::kBack);
    if (const ActionState* jump = input.action(InputMap::kJump)) {
        input.jumpPressed = jump->pressed;
        input.jumpHeld = jump->held;
    }
    if (const ActionState* action = input.action(InputMap::kAction)) {
        input.actionPressed = action->pressed;
        input.actionHeld = action->held;
    }
    return input;
}

std::optional<std::string> Input::capturedBinding() const {
    for (int code = 0; code < SDL_SCANCODE_COUNT; ++code) {
        if (pressedKeys_[static_cast<std::size_t>(code)] && code != SDL_SCANCODE_ESCAPE) {
            const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(code));
            if (name && *name) {
                return std::string(kKeyPrefix) + name;
            }
        }
    }
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b) {
        const auto button = static_cast<SDL_GamepadButton>(b);
        if (button != SDL_GAMEPAD_BUTTON_GUIDE && pressed(button)) {
            if (const char* name = SDL_GetGamepadStringForButton(button)) {
                return std::string(kButtonPrefix) + name;
            }
        }
    }
    constexpr float kCapture = 0.6f;
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a) {
        const auto which = static_cast<SDL_GamepadAxis>(a);
        const float now = axis(which);
        const float before = previousAxes_[static_cast<std::size_t>(a)];
        const char* name = SDL_GetGamepadStringForAxis(which);
        if (!name) {
            continue;
        }
        if (now >= kCapture && before < kCapture) {
            return std::string(kAxisPrefix) + name + "+";
        }
        if (now <= -kCapture && before > -kCapture) {
            return std::string(kAxisPrefix) + name + "-";
        }
    }
    return std::nullopt;
}

bool Input::isGamepadBinding(std::string_view binding) {
    return binding.starts_with(kButtonPrefix) || binding.starts_with(kAxisPrefix);
}

bool Input::isValidBinding(std::string_view binding) {
    return parse(binding).has_value();
}

std::string Input::bindingLabel(std::string_view binding) {
    const auto parsed = parse(binding);
    if (!parsed) {
        return std::string(binding) + " (inválida)";
    }
    switch (parsed->kind) {
    case ParsedBinding::Kind::Key: {
        static const std::pair<SDL_Scancode, const char*> kNames[] = {
            {SDL_SCANCODE_SPACE, "Espaço"},          {SDL_SCANCODE_RETURN, "Enter"},
            {SDL_SCANCODE_LEFT, "Seta esquerda"},    {SDL_SCANCODE_RIGHT, "Seta direita"},
            {SDL_SCANCODE_UP, "Seta para cima"},     {SDL_SCANCODE_DOWN, "Seta para baixo"},
            {SDL_SCANCODE_LSHIFT, "Shift esquerdo"}, {SDL_SCANCODE_RSHIFT, "Shift direito"},
            {SDL_SCANCODE_LCTRL, "Ctrl esquerdo"},   {SDL_SCANCODE_RCTRL, "Ctrl direito"},
            {SDL_SCANCODE_LALT, "Alt esquerdo"},     {SDL_SCANCODE_RALT, "Alt direito"},
            {SDL_SCANCODE_ESCAPE, "Esc"},            {SDL_SCANCODE_KP_ENTER, "Enter (teclado numérico)"},
        };
        for (const auto& [code, name] : kNames) {
            if (code == parsed->key) {
                return name;
            }
        }
        const char* name = SDL_GetScancodeName(parsed->key);
        return name && *name ? name : std::string(binding.substr(kKeyPrefix.size()));
    }
    case ParsedBinding::Kind::Button: {
        static const std::pair<SDL_GamepadButton, const char*> kNames[] = {
            {SDL_GAMEPAD_BUTTON_SOUTH, "A / Cruz"},         {SDL_GAMEPAD_BUTTON_EAST, "B / Círculo"},
            {SDL_GAMEPAD_BUTTON_WEST, "X / Quadrado"},      {SDL_GAMEPAD_BUTTON_NORTH, "Y / Triângulo"},
            {SDL_GAMEPAD_BUTTON_BACK, "Select / Share"},    {SDL_GAMEPAD_BUTTON_START, "Start / Options"},
            {SDL_GAMEPAD_BUTTON_LEFT_STICK, "L3"},          {SDL_GAMEPAD_BUTTON_RIGHT_STICK, "R3"},
            {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "LB / L1"},  {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "RB / R1"},
            {SDL_GAMEPAD_BUTTON_DPAD_UP, "Direcional cima"}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, "Direcional baixo"},
            {SDL_GAMEPAD_BUTTON_DPAD_LEFT, "Direcional esquerda"},
            {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "Direcional direita"},
        };
        for (const auto& [button, name] : kNames) {
            if (button == parsed->button) {
                return name;
            }
        }
        return "Botão " + std::string(binding.substr(kButtonPrefix.size()));
    }
    case ParsedBinding::Kind::Axis: {
        const bool plus = parsed->positive;
        switch (parsed->axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: return plus ? "Analógico esq. direita" : "Analógico esq. esquerda";
        case SDL_GAMEPAD_AXIS_LEFTY: return plus ? "Analógico esq. baixo" : "Analógico esq. cima";
        case SDL_GAMEPAD_AXIS_RIGHTX: return plus ? "Analógico dir. direita" : "Analógico dir. esquerda";
        case SDL_GAMEPAD_AXIS_RIGHTY: return plus ? "Analógico dir. baixo" : "Analógico dir. cima";
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return "LT / L2";
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return "RT / R2";
        default: return std::string(binding.substr(kAxisPrefix.size()));
        }
    }
    }
    return std::string(binding);
}

} // namespace izi
