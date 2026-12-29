#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// 볼륨 라이트맵 벽돌 atlas의 배치다(Docs/Design/Ignis 14.17.7절). 굽기와 레벨 쿠킹이 함께 쓴다.
// 벽돌의 번호는 atlas를 x, y, z 순으로 편 자리다.
//
// 사용 예:
//   const IntVec3 atlas = VolumeBrickAtlasSize(count);
//   const IntVec3 slot = VolumeBrickAtlasSlot(atlas, brick);

// 색인이 벽돌 자리를 축마다 8 bit로 적으므로 atlas의 한 축에 이보다 많이 놓지 않는다.
inline constexpr uint32 VolumeBrickAtlasAxis = 256;
// atlas 하나에 놓는 벽돌 수의 상한이다.
inline constexpr uint32 VolumeBrickAtlasCapacity =
    VolumeBrickAtlasAxis * VolumeBrickAtlasAxis * VolumeBrickAtlasAxis;

// 벽돌 count개를 놓는 atlas의 벽돌 수다. z와 y를 되도록 작게 정하고 x를 맞춰 줄이므로, 비는 자리는
// y × z보다 적다. count는 1 이상 VolumeBrickAtlasCapacity 이하다.
constexpr IntVec3 VolumeBrickAtlasSize(uint32 count) noexcept {
    constexpr uint32 Axis = VolumeBrickAtlasAxis;
    const uint32 z = (count + Axis * Axis - 1) / (Axis * Axis);
    const uint32 y = (count + Axis * z - 1) / (Axis * z);
    const uint32 x = (count + y * z - 1) / (y * z);
    return IntVec3(static_cast<int32>(x), static_cast<int32>(y), static_cast<int32>(z));
}

// 크기가 atlas인 atlas에서 번호가 brick인 벽돌의 자리다.
constexpr IntVec3 VolumeBrickAtlasSlot(const IntVec3& atlas, uint32 brick) noexcept {
    const uint32 x = static_cast<uint32>(atlas.x);
    const uint32 y = static_cast<uint32>(atlas.y);
    return IntVec3(static_cast<int32>(brick % x), static_cast<int32>(brick / x % y),
                   static_cast<int32>(brick / x / y));
}

// 색인 칸의 순서다(z, y, x). 조각의 벽돌은 이 순서로 늘어놓는다(VolumeLightmapData의
// subLevelBrickPositions).
constexpr bool VolumeBrickPositionLess(const IntVec3& left, const IntVec3& right) noexcept {
    if (left.z != right.z) {
        return left.z < right.z;
    }

    return left.y != right.y ? left.y < right.y : left.x < right.x;
}

} // namespace rocks
