#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 목표에서 떨어진 위치(MotionWarpTarget::locationOffset)를 재는 축이다(Docs/Design/MotionWarping
// 2.2절 — UE EWarpTargetLocationOffsetDirection).
ROCKS_ENUM(ScriptType)
enum class MotionWarpOffsetSpace : uint8 {
    // 목표로 삼은 컴포넌트나 본의 축이다.
    Target = 0,
    // x는 목표에서 이 Actor를 향하는 방향, y는 위와 x에 직각, z는 x와 y에 직각이다. 목표를 줄 때 한
    // 번 정하고 그대로 쓴다.
    TowardOwner = 1,
    World = 2
};

} // namespace rocks
