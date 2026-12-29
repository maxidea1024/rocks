#include "InputKeyListener.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

using input::InputKey;

namespace {

static_assert(static_cast<uint32>(input::GamepadAxisKey::LeftX) ==
                      static_cast<uint32>(input::GamepadAxis::LeftX) &&
                  static_cast<uint32>(input::GamepadAxisKey::RightTrigger) ==
                      static_cast<uint32>(input::GamepadAxis::RightTrigger),
              "The gamepad axis keys start with the device axes in the same order");

} // namespace

void InputKeyListener::Start() noexcept {
    for (PadBaseline& pad : pads_) {
        pad = PadBaseline();
    }
}

Optional<InputKey> InputKeyListener::HearKey(const input::InputEvent& event) const noexcept {
    const InputKey key = InputKey::FromKey(event.key);
    if (event.type != input::InputEventType::KeyDown || event.repeat || !key.IsValid()) {
        return {};
    }

    return key;
}

Optional<InputKey> InputKeyListener::HearPointer(const ui::PointerEvent& event) const noexcept {
    if (event.source != ui::PointerSource::Mouse) {
        return {};
    }

    if (event.type == ui::PointerEventType::Down) {
        return InputKey::FromMouseButton(event.button);
    }

    if (event.type == ui::PointerEventType::Wheel && event.wheel != 0.0f) {
        return InputKey::FromMouseAxis(input::MouseAxisKey::MouseWheel);
    }

    return {};
}

Optional<InputKey> InputKeyListener::HearGamepads(const input::InputState& pads) noexcept {
    Optional<InputKey> button;
    Optional<InputKey> axis;
    float furthest = InputKeyAxisThreshold;
    for (uint32 index = 0; index < input::MaxGamepads; ++index) {
        PadBaseline& pad = pads_[index];
        if (!pads.IsGamepadConnected(index)) {
            pad = PadBaseline();
            continue;
        }

        const bool first = !pad.seen;
        pad.seen = true;
        for (uint32 at = 0; !first && !button.HasValue() && at < input::GamepadButtonCount; ++at) {
            const auto pressed = static_cast<input::GamepadButton>(at);
            if (pads.WasPressed(index, pressed)) {
                button = InputKey::FromGamepadButton(pressed);
            }
        }

        for (uint32 at = 0; at < input::GamepadAxisCount; ++at) {
            const float tilt =
                math::Abs(pads.GamepadAxisRawValue(index, static_cast<input::GamepadAxis>(at)));
            if (tilt <= InputKeyAxisThreshold) {
                pad.armed[at] = true;
            } else if (pad.armed[at] && tilt > furthest) {
                furthest = tilt;
                axis = InputKey::FromGamepadAxis(static_cast<input::GamepadAxisKey>(at));
            }
        }
    }

    return button.HasValue() ? button : axis;
}

} // namespace rocks::editor
