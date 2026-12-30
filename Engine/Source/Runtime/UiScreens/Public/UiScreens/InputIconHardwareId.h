#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 패드 하드웨어 정체 하나다(UE FInputDeviceIdentifierPair — Docs/Design/UiToolkit 51.7절 UG3a
// 1·7항). 하드웨어로 패드 이름을 고르는 일은 Input 모듈에 장치 정체가 생긴 뒤라(51.4절) 지금은
// 저장만 한다.
ROCKS_STRUCT()
struct InputIconHardwareId {
    ROCKS_GENERATED_BODY()

    explicit InputIconHardwareId(Allocator& allocator) noexcept
        : deviceName(allocator), hardwareId(allocator) {
    }

    // 입력 장치 계열 이름이다(UE InputDeviceName — 예: "XInputController").
    ROCKS_PROPERTY(Edit, Category = "Hardware") String deviceName;
    // 하드웨어 식별 문자열이다(UE HardwareDeviceIdentifier).
    ROCKS_PROPERTY(Edit, Category = "Hardware") String hardwareId;
};

} // namespace rocks::ui
