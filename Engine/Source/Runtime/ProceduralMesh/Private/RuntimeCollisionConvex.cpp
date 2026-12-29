#include "SolidShapeChecks.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <ProceduralMesh/RuntimeCollisionConvex.h>
#include <World/Physics/ConvexHullPoints.h>

namespace rocks {

static_assert(detail::MinConvexPoints == ConvexHullMinPoints,
              "the convex check must use the smallest hull of the physics scene");

bool IsUsableCollisionConvex(Span<const Vec3> points) noexcept {
    return detail::IsSolidConvex(points);
}

Result<BodyShapeElement> MakeCollisionConvexElement(Span<const Vec3> points,
                                                    Allocator& allocator) noexcept {
    using ElementResult = Result<BodyShapeElement>;
    auto hull = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
    if (!hull) {
        return ElementResult::Failure(hull.Error());
    }
    if (auto reserved = hull.Value()->points.TryReserve(points.Size()); !reserved) {
        return ElementResult::Failure(reserved.Error());
    }

    for (const Vec3& point : points) {
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)hull.Value()->points.TryPushBack(Vec3d(point));
    }

    return ElementResult::Success(BodyShapeElement::RuntimeConvex(Move(hull.Value())));
}

bool HasCollisionArea(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    return detail::HasArea(a, b, c);
}

} // namespace rocks
