#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 카메라 초점 방법이다(UE ECameraFocusMethod — 37.11.1절). DoNotOverride는 장면 후처리 값을 두고,
// Manual은 수동 거리, Tracking은 대상 점, Disable은 DOF를 끈다(초점 거리 0으로 덮음).
ROCKS_ENUM()
enum class CameraFocusMethod : uint8 {
    DoNotOverride,
    Manual,
    Tracking,
    Disable
};

} // namespace rocks
