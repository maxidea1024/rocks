#include "AndroidPadState.h"

#include "AndroidInputCodes.h"

namespace rocks::platform::android {

namespace {

// HAT 축이 방향 버튼으로 눌렸다고 보는 경계다.
constexpr float HatPressThreshold = 0.5f;

constexpr uint32 LeftTriggerBit = 1u << 0;
constexpr uint32 RightTriggerBit = 1u << 1;

constexpr uint32 PadButtonBit(input::GamepadButton button) noexcept {
    return 1u << static_cast<uint32>(button);
}

constexpr uint32 PadAxisIndex(input::GamepadAxis axis) noexcept {
    return static_cast<uint32>(axis);
}

// 키코드의 버튼 비트다(버튼이 아니면 0).
uint32 PadButtonsOf(int32 code) noexcept {
    using input::GamepadButton;
    switch (code) {
    case KeyCodeButtonA:
    case KeyCodeDpadCenter:
        return PadButtonBit(GamepadButton::South);
    case KeyCodeButtonB:
        return PadButtonBit(GamepadButton::East);
    case KeyCodeButtonX:
        return PadButtonBit(GamepadButton::West);
    case KeyCodeButtonY:
        return PadButtonBit(GamepadButton::North);
    case KeyCodeButtonL1:
        return PadButtonBit(GamepadButton::LeftShoulder);
    case KeyCodeButtonR1:
        return PadButtonBit(GamepadButton::RightShoulder);
    case KeyCodeButtonSelect:
    case KeyCodeBack:
        return PadButtonBit(GamepadButton::Back);
    case KeyCodeButtonStart:
    case KeyCodeMenu:
        return PadButtonBit(GamepadButton::Start);
    case KeyCodeButtonThumbLeft:
        return PadButtonBit(GamepadButton::LeftThumb);
    case KeyCodeButtonThumbRight:
        return PadButtonBit(GamepadButton::RightThumb);
    case KeyCodeDpadUp:
        return PadButtonBit(GamepadButton::DPadUp);
    case KeyCodeDpadDown:
        return PadButtonBit(GamepadButton::DPadDown);
    case KeyCodeDpadLeft:
        return PadButtonBit(GamepadButton::DPadLeft);
    case KeyCodeDpadRight:
        return PadButtonBit(GamepadButton::DPadRight);
    default:
        return 0;
    }
}

// 키코드의 트리거 비트다(트리거가 아니면 0).
uint32 PadTriggersOf(int32 code) noexcept {
    switch (code) {
    case KeyCodeButtonL2:
        return LeftTriggerBit;
    case KeyCodeButtonR2:
        return RightTriggerBit;
    default:
        return 0;
    }
}

float LargerAxis(float left, float right) noexcept {
    return left > right ? left : right;
}

} // namespace

bool AndroidPadState::IsPadKey(int32 code) noexcept {
    return PadButtonsOf(code) != 0 || PadTriggersOf(code) != 0;
}

void AndroidPadState::Connect(bool triggerAxes) noexcept {
    *this = AndroidPadState{};
    connected_ = true;
    triggerAxes_ = triggerAxes;
}

void AndroidPadState::Disconnect() noexcept {
    *this = AndroidPadState{};
}

void AndroidPadState::SetKey(int32 code, bool down) noexcept {
    const uint32 buttons = PadButtonsOf(code);
    // 트리거 축이 있는 장치는 축만 본다(버튼까지 넣으면 조금 당겨도 1로 튄다).
    const uint32 triggers = triggerAxes_ ? 0u : PadTriggersOf(code);
    if (down) {
        keyButtons_ |= buttons;
        keyTriggers_ |= triggers;
        latchedButtons_ |= buttons;
        latchedTriggers_ |= triggers;
    } else {
        keyButtons_ &= ~buttons;
        keyTriggers_ &= ~triggers;
    }
}

void AndroidPadState::SetAxes(const PadAxes& axes) noexcept {
    using input::GamepadAxis;
    using input::GamepadButton;
    axes_[PadAxisIndex(GamepadAxis::LeftX)] = axes.x;
    axes_[PadAxisIndex(GamepadAxis::LeftY)] = -axes.y;
    axes_[PadAxisIndex(GamepadAxis::RightX)] = axes.z;
    axes_[PadAxisIndex(GamepadAxis::RightY)] = -axes.rz;
    axes_[PadAxisIndex(GamepadAxis::LeftTrigger)] = LargerAxis(axes.leftTrigger, axes.brake);
    axes_[PadAxisIndex(GamepadAxis::RightTrigger)] = LargerAxis(axes.rightTrigger, axes.gas);
    uint32 hat = 0;
    hat |= axes.hatX < -HatPressThreshold ? PadButtonBit(GamepadButton::DPadLeft) : 0u;
    hat |= axes.hatX > HatPressThreshold ? PadButtonBit(GamepadButton::DPadRight) : 0u;
    hat |= axes.hatY < -HatPressThreshold ? PadButtonBit(GamepadButton::DPadUp) : 0u;
    hat |= axes.hatY > HatPressThreshold ? PadButtonBit(GamepadButton::DPadDown) : 0u;
    latchedButtons_ |= hat & ~hatButtons_;
    hatButtons_ = hat;
}

input::GamepadSnapshot AndroidPadState::Snapshot() const noexcept {
    return Compose(keyButtons_ | hatButtons_, keyTriggers_);
}

bool AndroidPadState::PendingPress(input::GamepadSnapshot& pressed) const noexcept {
    const uint32 buttons = keyButtons_ | hatButtons_;
    if ((latchedButtons_ & ~buttons) == 0 && (latchedTriggers_ & ~keyTriggers_) == 0) {
        return false;
    }

    pressed = Compose(buttons | latchedButtons_, keyTriggers_ | latchedTriggers_);
    return true;
}

void AndroidPadState::ClearPending() noexcept {
    latchedButtons_ = 0;
    latchedTriggers_ = 0;
}

input::GamepadSnapshot AndroidPadState::Compose(uint32 buttons, uint32 triggers) const noexcept {
    input::GamepadSnapshot snapshot;
    snapshot.connected = connected_;
    snapshot.buttons = buttons;
    for (uint32 axis = 0; axis < input::GamepadAxisCount; ++axis) {
        snapshot.axes[axis] = axes_[axis];
    }

    if ((triggers & LeftTriggerBit) != 0) {
        snapshot.axes[PadAxisIndex(input::GamepadAxis::LeftTrigger)] = 1.0f;
    }

    if ((triggers & RightTriggerBit) != 0) {
        snapshot.axes[PadAxisIndex(input::GamepadAxis::RightTrigger)] = 1.0f;
    }

    return snapshot;
}

} // namespace rocks::platform::android
