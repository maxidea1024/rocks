#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 고정하는 본을 어떻게 돌리는지다(Docs/Design/PoseRetarget 4.3절 — UE EPinBoneRotationMode).
ROCKS_ENUM()
enum class PinRotationMode : uint8 {
    // from의 회전이다.
    Rotation,
    // 리타깃 pose에서 두 본의 회전이 어긋난 만큼을 지킨다.
    RotationWithOffset,
};

} // namespace rocks
