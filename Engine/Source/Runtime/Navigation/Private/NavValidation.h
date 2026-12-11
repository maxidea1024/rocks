#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

namespace rocks::navigation {

// 성분이 모두 유한한지다.
inline bool IsFiniteVector(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

// 반 크기 상자로 쓸 수 있는지다(성분이 유한하고 0 이상).
inline bool IsValidExtent(const Vec3d& extent) noexcept {
    return IsFiniteVector(extent) && extent.x >= 0.0 && extent.y >= 0.0 && extent.z >= 0.0;
}

} // namespace rocks::navigation
