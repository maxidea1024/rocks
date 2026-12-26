#include <MeshTools/Collision/CollisionHull.h>

#include <Cloth/ConvexHullTriangles.h>

namespace rocks {

Result<bool> BuildCollisionHullTriangles(Span<const Vec3d> points,
                                         Array<uint32>& triangles) noexcept {
    triangles.Clear();
    Array<Vec3> local(triangles.GetAllocator());
    if (auto reserved = local.TryReserve(points.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const Vec3d& point : points) {
        (void)local.TryPushBack(Vec3(point - points[0]));
    }

    return BuildConvexHullTriangles(local.View(), triangles);
}

Result<bool> CompleteCollisionHull(ConvexGeometry& geometry) noexcept {
    if (!geometry.indices.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    return BuildCollisionHullTriangles(geometry.vertices.View(), geometry.indices);
}

} // namespace rocks
