#include <UiScreens/TouchControlsAsset.h>

namespace rocks::ui {

namespace {

enum class TouchControlKeyState : uint8 {
    Valid,
    Unknown,
    Unsupported
};

// 가상 스틱이 보낼 수 있는 키인지다(패드 버튼·패드 1D 축·키보드 — 5.3절).
bool TouchControlSends(input::InputKey key) noexcept {
    switch (key.kind) {
    case input::InputKeyKind::Keyboard:
    case input::InputKeyKind::GamepadButton:
        return true;
    case input::InputKeyKind::GamepadAxis:
        return key.code < input::GamepadAxisCount;
    default:
        return false;
    }
}

// name을 키로 읽는다. 빈 이름은 fallback이다. 쓸 수 없으면 out은 None이다.
TouchControlKeyState TouchControlKey(const String& name, input::GamepadAxisKey fallback,
                                     input::InputKey& out) noexcept {
    out = input::InputKey{};
    if (name.IsEmpty()) {
        out = input::InputKey::FromGamepadAxis(fallback);
        return TouchControlKeyState::Valid;
    }

    auto parsed = input::ParseInputKey(name.View());
    if (!parsed) {
        return TouchControlKeyState::Unknown;
    }

    if (!TouchControlSends(parsed.Value())) {
        return TouchControlKeyState::Unsupported;
    }

    out = parsed.Value();
    return TouchControlKeyState::Valid;
}

// 빈 키의 기본값이다: 첫 컨트롤은 왼쪽 스틱, 나머지는 오른쪽 스틱(UE SVirtualJoystick::Tick).
input::GamepadAxisKey TouchControlDefaultKey(usize control, bool vertical) noexcept {
    if (control == 0) {
        return vertical ? input::GamepadAxisKey::LeftY : input::GamepadAxisKey::LeftX;
    }

    return vertical ? input::GamepadAxisKey::RightY : input::GamepadAxisKey::RightX;
}

bool TouchControlIsEmptySize(Vec2 size) noexcept {
    return size.x == 0.0f || size.y == 0.0f;
}

Result<void> TouchControlReport(Array<TouchControlsDiagnostic>& out,
                                TouchControlsDiagnosticKind kind, usize control,
                                bool altKey) noexcept {
    TouchControlsDiagnostic diagnostic;
    diagnostic.kind = kind;
    diagnostic.control = static_cast<uint32>(control);
    diagnostic.altKey = altKey;
    return out.TryPushBack(diagnostic);
}

Result<void> TouchControlReportKey(Array<TouchControlsDiagnostic>& out, TouchControlKeyState state,
                                   usize control, bool altKey) noexcept {
    if (state == TouchControlKeyState::Valid) {
        return Result<void>::Success();
    }

    return TouchControlReport(out,
                              state == TouchControlKeyState::Unknown
                                  ? TouchControlsDiagnosticKind::UnknownKey
                                  : TouchControlsDiagnosticKind::UnsupportedKey,
                              control, altKey);
}

} // namespace

Result<void> TouchControlsAsset::BuildControls(Array<VirtualJoystickControl>& out) const noexcept {
    Array<VirtualJoystickControl> built(out.GetAllocator());
    if (auto reserved = built.TryReserve(controls.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < controls.Size(); ++index) {
        const TouchControl& source = controls[index];
        VirtualJoystickControl control;
        control.treatAsButton = source.treatAsButton;
        control.center = source.center;
        control.visualSize = source.visualSize;
        control.thumbSize = source.thumbSize;
        control.interactionSize = source.interactionSize;
        control.inputScale = source.inputScale;
        (void)TouchControlKey(source.mainKey, TouchControlDefaultKey(index, false),
                              control.mainKey);
        if (!source.treatAsButton) {
            (void)TouchControlKey(source.altKey, TouchControlDefaultKey(index, true),
                                  control.altKey);
        }

        (void)built.TryPushBack(control);
    }

    out = Move(built);
    return Result<void>::Success();
}

VirtualJoystickSettings TouchControlsAsset::JoystickSettings() const noexcept {
    VirtualJoystickSettings settings;
    settings.activeOpacity = activeOpacity;
    settings.inactiveOpacity = inactiveOpacity;
    settings.timeUntilDeactiveMs = timeUntilDeactiveMs;
    settings.timeUntilResetMs = timeUntilResetMs;
    settings.activationDelayMs = activationDelayMs;
    settings.startupDelayMs = startupDelayMs;
    settings.preventRecenter = preventRecenter;
    return settings;
}

Result<void> TouchControlsAsset::Diagnose(Array<TouchControlsDiagnostic>& out) const noexcept {
    for (usize index = 0; index < controls.Size(); ++index) {
        const TouchControl& control = controls[index];
        input::InputKey key;
        const TouchControlKeyState main =
            TouchControlKey(control.mainKey, TouchControlDefaultKey(index, false), key);
        if (auto reported = TouchControlReportKey(out, main, index, false); !reported) {
            return reported;
        }

        if (!control.treatAsButton) {
            const TouchControlKeyState alt =
                TouchControlKey(control.altKey, TouchControlDefaultKey(index, true), key);
            if (auto reported = TouchControlReportKey(out, alt, index, true); !reported) {
                return reported;
            }
        } else if (!control.altKey.IsEmpty()) {
            if (auto reported =
                    TouchControlReport(out, TouchControlsDiagnosticKind::UnusedAltKey, index, true);
                !reported) {
                return reported;
            }
        }

        if (TouchControlIsEmptySize(control.interactionSize)) {
            if (auto reported = TouchControlReport(
                    out, TouchControlsDiagnosticKind::NoInteractionArea, index, false);
                !reported) {
                return reported;
            }
        }

        if (!control.treatAsButton && TouchControlIsEmptySize(control.visualSize)) {
            if (auto reported = TouchControlReport(out, TouchControlsDiagnosticKind::NoStickRange,
                                                   index, false);
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
