#include <Cloth/ConvexHullTriangles.h>

#include "ClothConvexHull.h"

namespace rocks {

Result<bool> BuildConvexHullTriangles(Span<const Vec3> points, Array<uint32>& triangles) noexcept {
    triangles.Clear();
    for (const Vec3& point : points) {
        if (!point.IsFinite()) {
            return Result<bool>::Success(false);
        }
    }

    cloth_convex::ClothConvexHull hull(triangles.GetAllocator());
    auto solved = cloth_convex::SolveClothConvexHull(points, hull);
    if (!solved || !solved.Value()) {
        return solved;
    }

    if (auto reserved = triangles.TryReserve(hull.triangles.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    // hull 밖의 점은 ClothOrient3Sign > 0이고, 이는 Cross(b − a, c − a)가 안쪽을 보는 감김이다(엔진
    // 메시의 앞면이 바깥인 감김).
    for (const int32 vertex : hull.triangles) {
        (void)triangles.TryPushBack(static_cast<uint32>(vertex));
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
