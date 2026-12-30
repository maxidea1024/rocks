#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// clipmap 페이지 좌표 계산이다(VoxelConeTracing·VoxelClipmap이 함께 쓴다).
namespace rocks::render {

inline int32 VoxelFloorDiv(double value, double size) noexcept {
    return static_cast<int32>(platform::PlatformMath::Floor(value / size));
}

// 음수도 [0, n)으로 가는 나머지다.
constexpr int32 VoxelWrap(int32 value, int32 n) noexcept {
    const int32 r = value % n;
    return r < 0 ? r + n : r;
}

inline int32 VoxelChebyshev(const IntVec3& a, const IntVec3& b) noexcept {
    return math::Max(math::Abs(a.x - b.x), math::Max(math::Abs(a.y - b.y), math::Abs(a.z - b.z)));
}

} // namespace rocks::render
