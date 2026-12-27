#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 구간의 끝에서 Actor가 향할 방향이다(Docs/Design/MotionWarping 3.4절 — UE
// EMotionWarpRotationType).
ROCKS_ENUM()
enum class MotionWarpRotationType : uint8 {
    // 목표의 방향이다.
    Target = 0,
    // 목표를 수평으로 바라보는 방향이다.
    Facing = 1
};

} // namespace rocks
