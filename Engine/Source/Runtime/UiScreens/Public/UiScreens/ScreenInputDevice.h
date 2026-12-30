#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 플레이어 입력 장치 종류다(UE ECommonInputType — Docs/Design/UiToolkit 39.7절). 아이콘 자료의
// 장치(InputIconSet::device)와 설정의 기본 장치도 이 값이다.
ROCKS_ENUM()
enum class ScreenInputDevice : uint8 {
    KeyboardMouse,
    Gamepad,
    Touch
};

// 입력 장치 종류 수와 모든 장치를 켠 마스크다(장치마다 bit 하나).
inline constexpr uint8 ScreenInputDeviceCount = static_cast<uint8>(ScreenInputDevice::Touch) + 1;
inline constexpr uint8 AllScreenInputDevices = (1u << ScreenInputDeviceCount) - 1;

// 장치 하나의 마스크 bit다(범위 밖 값은 0).
constexpr uint8 ScreenInputDeviceBit(ScreenInputDevice device) noexcept {
    return static_cast<uint8>(device) < ScreenInputDeviceCount
               ? static_cast<uint8>(1u << static_cast<uint8>(device))
               : 0;
}

} // namespace rocks::ui
