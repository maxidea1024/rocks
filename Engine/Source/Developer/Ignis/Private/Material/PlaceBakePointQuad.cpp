#include "PlaceBakePointQuad.h"

#include "BakeSupplyInstance.h"
#include "BakeSupplyMesh.h"
#include "BakeSupplyPlace.h"

#include <Core/Assert.h>

namespace rocks::bake_material {

void PlaceBakePointQuad(const BakeSupplyMesh& mesh, const BakeSupplyInstance& instance,
                        const BakePointQuadHit& hit, uint32 quad, Span<BakeSupplyPoint> points,
                        Span<float> barycentrics) noexcept {
    // 두 변이 이보다 나란하면 넓이가 없는 삼각형으로 본다(sin²).
    constexpr double MinSineSquared = 1.0e-12;
    ROCKS_ASSERT(points.Size() == BakeMaterialLanes &&
                 barycentrics.Size() == BakeMaterialLanes * BakeMaterialBarycentrics);
    const usize first = static_cast<usize>(hit.triangle) * BakeMaterialCorners;
    const auto cornerOf = [&](uint32 corner) noexcept {
        return Vec3d(mesh.positions[mesh.indices[first + corner]]);
    };
    const Vec3d edge1 = instance.localToWorld.TransformVector(cornerOf(1) - cornerOf(0));
    const Vec3d edge2 = instance.localToWorld.TransformVector(cornerOf(2) - cornerOf(0));
    const double length1 = Dot(edge1, edge1);
    const double length2 = Dot(edge2, edge2);
    const double cosine = Dot(edge1, edge2);
    const double determinant = length1 * length2 - cosine * cosine;
    const bool hasArea = determinant > MinSineSquared * length1 * length2;
    const auto columnOf = [](uint32 texel) noexcept {
        return static_cast<double>(texel % BakeMaterialQuadLanes);
    };
    const auto rowOf = [](uint32 texel) noexcept {
        return static_cast<double>(texel / BakeMaterialQuadLanes);
    };
    for (uint32 texel = 0; texel < BakeMaterialQuadTexels; ++texel) {
        const double x = columnOf(texel) - columnOf(hit.texel);
        const double y = rowOf(texel) - rowOf(hit.texel);
        Vec2d weights = hit.barycentric;
        if (hasArea) {
            // 두 변으로 offset에 가장 가까운 벡터를 만드는 계수다. 평면에 수직으로 내린 것과 같다.
            const Vec3d offset = hit.stepX * x + hit.stepY * y;
            const double along1 = Dot(offset, edge1);
            const double along2 = Dot(offset, edge2);
            weights.x += (along1 * length2 - along2 * cosine) / determinant;
            weights.y += (along2 * length1 - along1 * cosine) / determinant;
        }

        const uint32 lane = BakeMaterialQuadLane(quad, texel);
        points[lane] = BakeSupplyPoint{hit.triangle, hit.isFront,
                                       Vec2d(hit.position.x + x, hit.position.y + y)};
        barycentrics[lane * BakeMaterialBarycentrics] = static_cast<float>(weights.x);
        barycentrics[lane * BakeMaterialBarycentrics + 1] = static_cast<float>(weights.y);
    }
}

} // namespace rocks::bake_material
