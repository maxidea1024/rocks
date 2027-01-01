#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// UE FVector::IsNearlyZero 기본 허용 오차다(UE_KINDA_SMALL_NUMBER — 빈 자리, Bodies.cpp:95–98).
inline constexpr double EmptyInstanceSlotScale = 1.0e-4;

// 월드 scale이 거의 0인 빈 자리다. 물리 body도 navmesh 형상도 만들지 않는다(PhysicsModule 13.3절,
// Navigation 13.2절).
inline bool IsEmptySlotScale(const Vec3d& scale) noexcept {
    return math::Abs(scale.x) <= EmptyInstanceSlotScale &&
           math::Abs(scale.y) <= EmptyInstanceSlotScale &&
           math::Abs(scale.z) <= EmptyInstanceSlotScale;
}

} // namespace rocks
