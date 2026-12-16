#include "ClothCollisionConvexSource.h"

#include <Core/Diagnostics/Log.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <PhysicsAssets/SimpleCollision.h>

#include "ClothLog.h"

namespace rocks::cloth_convex {

Result<void> MakeClothConvexFromElement(const CollisionConvex& element,
                                        const ConvexGeometry& geometry,
                                        ClothConvexFaces& out) noexcept {
    Allocator& allocator = out.planes.GetAllocator();
    Array<Vec3d> baked(allocator);
    bool identity = false;
    if (auto made = BakeConvexPoints(element, geometry, baked, identity); !made) {
        return made;
    }

    if (identity) {
        Log::Warning(cloth_solver::LogCloth,
                     "Invalid convex collision transform: baking with identity.");
    }

    Array<Vec3> points(allocator);
    if (auto reserved = points.TryReserve(baked.Size()); !reserved) {
        return reserved;
    }

    for (const Vec3d& point : baked) {
        (void)points.TryPushBack(Vec3(static_cast<float>(point.x), static_cast<float>(point.y),
                                      static_cast<float>(point.z)));
    }

    return MakeClothConvexFaces(Span<const Vec3>(points.Data(), points.Size()), out);
}

} // namespace rocks::cloth_convex
