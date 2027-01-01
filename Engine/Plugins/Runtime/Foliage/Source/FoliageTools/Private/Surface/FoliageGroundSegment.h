#pragma once

#include <Core/Math/Vector3.h>
#include <FoliageTools/Placement/FoliageTraceSegment.h>

namespace rocks {

// 이미 놓은 식생의 바닥을 찾는 광선의 반 길이(cm)다(UE).
inline constexpr double FoliageGroundReach = 16.0;

// ground의 위아래로 바닥을 찾는 선분이다. up은 단위 벡터다.
inline FoliageTraceSegment FoliageGroundSegment(const Vec3d& ground, const Vec3d& up) noexcept {
    FoliageTraceSegment segment;
    segment.start = ground + up * FoliageGroundReach;
    segment.end = ground - up * FoliageGroundReach;
    return segment;
}

} // namespace rocks
