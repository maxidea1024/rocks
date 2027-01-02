#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 무작위로 돌리는 축이다(UE EPVRollPitchYawMode).
ROCKS_ENUM()
enum class PlantTurnAxis : uint8 {
    // 뻗는 쪽을 축으로 돈다.
    Roll,
    // 앞뒤로 기운다.
    Pitch,
    // 정면을 축으로 돈다.
    Yaw
};

} // namespace rocks::plant
