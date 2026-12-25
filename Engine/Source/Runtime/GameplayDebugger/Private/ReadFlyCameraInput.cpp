#include "ReadFlyCameraInput.h"

#include <Core/Math/MathUtility.h>
#include <Input/InputState.h>

namespace rocks::detail {

namespace {

using input::GamepadAxis;
using input::GamepadButton;
using input::InputState;
using input::Key;

double Axis(bool isPositive, bool isNegative) noexcept {
    return (isPositive ? 1.0 : 0.0) - (isNegative ? 1.0 : 0.0);
}

double Stick(const InputState& input, uint32 gamepad, GamepadAxis axis) noexcept {
    return static_cast<double>(input.GamepadAxisValue(gamepad, axis));
}

double Limited(double value) noexcept {
    return math::Clamp(value, -1.0, 1.0);
}

// 누르는 프레임은 한 번의 양만, 그다음부터는 누르고 있는 시간만큼 바뀐다.
void AddFovKeys(bool isPressed, bool isDown, double sign, FlyCameraInput& out) noexcept {
    if (isPressed) {
        out.fovDegrees += sign * FlyCamera::FovDegreesPerPress;
    } else if (isDown) {
        out.fovRate += sign * FlyCamera::FovDegreesPerSecond;
    }
}

} // namespace

FlyCameraInput ReadFlyCameraInput(const InputState& input, uint32 gamepad) noexcept {
    FlyCameraInput out;
    out.move.x = Limited(Axis(input.IsDown(Key::W) || input.IsDown(Key::Up),
                              input.IsDown(Key::S) || input.IsDown(Key::Down)) +
                         Stick(input, gamepad, GamepadAxis::LeftY));
    out.move.y = Limited(Axis(input.IsDown(Key::D), input.IsDown(Key::A)) +
                         Stick(input, gamepad, GamepadAxis::LeftX));
    out.move.z = Limited(Axis(input.IsDown(Key::E) || input.IsDown(Key::Space),
                              input.IsDown(Key::Q) || input.IsDown(Key::C)) +
                         Stick(input, gamepad, GamepadAxis::RightTrigger) -
                         Stick(input, gamepad, GamepadAxis::LeftTrigger));

    // 창의 y는 아래가 +다.
    out.yawDegrees = static_cast<double>(input.MouseDeltaX()) * FlyCamera::MouseDegreesPerPixel;
    out.pitchDegrees = -static_cast<double>(input.MouseDeltaY()) * FlyCamera::MouseDegreesPerPixel;
    out.yawRate = Limited(Axis(input.IsDown(Key::Right), input.IsDown(Key::Left)) +
                          Stick(input, gamepad, GamepadAxis::RightX)) *
                  FlyCamera::TurnDegreesPerSecond;
    out.pitchRate = Stick(input, gamepad, GamepadAxis::RightY) * FlyCamera::TurnDegreesPerSecond;

    out.speedSteps = static_cast<double>(input.MouseWheel()) +
                     Axis(input.WasPressed(gamepad, GamepadButton::RightShoulder),
                          input.WasPressed(gamepad, GamepadButton::LeftShoulder));
    AddFovKeys(input.WasPressed(Key::Comma) || input.WasPressed(gamepad, GamepadButton::DPadUp),
               input.IsDown(Key::Comma) || input.IsDown(gamepad, GamepadButton::DPadUp), 1.0, out);
    AddFovKeys(input.WasPressed(Key::Period) || input.WasPressed(gamepad, GamepadButton::DPadDown),
               input.IsDown(Key::Period) || input.IsDown(gamepad, GamepadButton::DPadDown), -1.0,
               out);
    return out;
}

} // namespace rocks::detail
