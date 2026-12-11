#pragma once

#include <Meta/Annotations.h>
#include <UiScreens/ScreenDeviceState.h>

namespace rocks::ui {

// 입력 장치 묶음이다(비트 플래그 — HardwareVisibilityWidget::deviceMask). 비트 번호는
// ScreenInputDevice 순서다(Docs/Design/UiToolkit 46.2절). UE CommonUI는 같은 판정을 플랫폼 특성
// 조회(CommonHardwareVisibilityBorder VisibilityQuery)로 한다.
ROCKS_ENUM(Flags)
enum class WidgetInputDeviceMask : uint8 {
    None = 0,
    KeyboardMouse = 1,
    Gamepad = 2,
    Touch = 4,
};

static_assert(static_cast<uint8>(WidgetInputDeviceMask::KeyboardMouse) ==
                  1u << static_cast<uint8>(ScreenInputDevice::KeyboardMouse),
              "WidgetInputDeviceMask::KeyboardMouse must match ScreenInputDevice::KeyboardMouse");
static_assert(static_cast<uint8>(WidgetInputDeviceMask::Gamepad) ==
                  1u << static_cast<uint8>(ScreenInputDevice::Gamepad),
              "WidgetInputDeviceMask::Gamepad must match ScreenInputDevice::Gamepad");
static_assert(static_cast<uint8>(WidgetInputDeviceMask::Touch) ==
                  1u << static_cast<uint8>(ScreenInputDevice::Touch),
              "WidgetInputDeviceMask::Touch must match ScreenInputDevice::Touch");

static_assert(ScreenInputDeviceCount == 3,
              "ScreenInputDevice changed; update WidgetInputDeviceMask");

inline constexpr WidgetInputDeviceMask AllWidgetInputDevices =
    static_cast<WidgetInputDeviceMask>(AllScreenInputDevices);

constexpr WidgetInputDeviceMask operator|(WidgetInputDeviceMask a,
                                          WidgetInputDeviceMask b) noexcept {
    return static_cast<WidgetInputDeviceMask>(static_cast<uint8>(a) | static_cast<uint8>(b));
}

// device가 mask에 들어 있는지다.
constexpr bool HasInputDevice(WidgetInputDeviceMask mask, ScreenInputDevice device) noexcept {
    return (static_cast<uint8>(mask) & (1u << static_cast<uint8>(device))) != 0;
}

} // namespace rocks::ui
