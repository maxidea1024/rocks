#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>

namespace rocks::navigation {

// 상자 꼭짓점 수다.
inline constexpr usize BoxCornerCount = 8;

// 상자의 꼭짓점 corner(0 이상 8 미만 — bit 0·1·2가 x·y·z의 최대 쪽)다.
inline Vec3d BoxCorner(const Box<double>& box, usize corner) noexcept {
    return Vec3d((corner & 1u) != 0 ? box.max.x : box.min.x,
                 (corner & 2u) != 0 ? box.max.y : box.min.y,
                 (corner & 4u) != 0 ? box.max.z : box.min.z);
}

// 상자 꼭짓점 8개를 visit에 넘긴다.
template <class Visit>
void ForEachCorner(const Box<double>& box, Visit&& visit) noexcept {
    for (usize corner = 0; corner < BoxCornerCount; ++corner) {
        visit(BoxCorner(box, corner));
    }
}

} // namespace rocks::navigation
