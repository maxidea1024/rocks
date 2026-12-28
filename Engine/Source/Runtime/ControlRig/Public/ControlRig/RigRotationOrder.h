#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 각도 셋을 돌리는 차례다. XYZ는 roll(X)을 먼저, pitch(Y)를 그다음, yaw(Z)를 마지막에 돌리며
// Rotator와 같다. 짐벌이 잠기는 축을 바꾸려고 다른 차례를 쓴다(UE EEulerRotationOrder).
ROCKS_ENUM()
enum class RigRotationOrder : uint8 {
    XYZ,
    XZY,
    YXZ,
    YZX,
    ZXY,
    ZYX
};

} // namespace rocks
