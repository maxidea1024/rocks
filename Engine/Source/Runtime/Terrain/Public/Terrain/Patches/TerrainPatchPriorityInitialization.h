#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 패치를 새로 놓거나 복사할 때 우선순위를 정하는 방법이다(Docs/Design/Terrain 15.4절 — UE
// ELandscapePatchPriorityInitialization).
ROCKS_ENUM()
enum class TerrainPatchPriorityInitialization : uint8 {
    // 붙은 edit layer에서 가장 높은 값보다 1 높다. 늘 맨 위에 놓인다.
    AcquireHighest,
    // 가진 값을 그대로 둔다.
    KeepOriginal,
    // 가진 값에 0.01을 더한다. 복사본이 원본 바로 위에 놓인다.
    SmallIncrement
};

} // namespace rocks
