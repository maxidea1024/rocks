#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// 볼륨 라이트맵의 가장 고운 벽돌 하나다(ListVolumeLightmapBricks의 결과).
struct VolumeLightmapFineBrick {
    friend constexpr bool operator==(const VolumeLightmapFineBrick&,
                                     const VolumeLightmapFineBrick&) noexcept = default;

    // 벽돌이 덮는 색인 칸이다.
    IntVec3 cell;
    // 벽돌의 번호다(VolumeBrickAtlas.h).
    uint32 number = 0;
};

} // namespace rocks
