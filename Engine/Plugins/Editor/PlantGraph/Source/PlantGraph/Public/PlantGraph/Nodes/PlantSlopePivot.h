#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 비탈이 기울 때의 중심이다(Docs/Design/Foliage 15.4절 — UE EPVSlopeTrunkPivotPoint).
ROCKS_ENUM()
enum class PlantSlopePivot : uint8 {
    // 원점이다. 여러 식물이 한 비탈에 선다.
    Origin,
    // 식물마다 자기 밑동이다. 밑동은 움직이지 않는다.
    Trunk
};

} // namespace rocks::plant
