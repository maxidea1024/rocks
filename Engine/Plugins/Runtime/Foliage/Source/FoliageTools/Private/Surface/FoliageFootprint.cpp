#include <FoliageTools/Surface/FoliageFootprint.h>

#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>

namespace rocks {

namespace {

// 이 비율의 높이까지가 밑동이다(UE GetLowBoundOriginRadius 계산의 0.1).
constexpr double FoliageFootprintHeight = 0.1;

template <class PositionAt>
FoliageFootprint MeasureFoliagePositions(usize count, PositionAt positionAt) noexcept {
    if (count == 0) {
        return {};
    }

    double lowest = positionAt(0).z;
    double highest = lowest;
    for (usize index = 1; index < count; ++index) {
        const double z = positionAt(index).z;
        lowest = math::Min(lowest, z);
        highest = math::Max(highest, z);
    }

    const double limit = lowest + (highest - lowest) * FoliageFootprintHeight;
    Vec2d low;
    Vec2d high;
    bool found = false;
    for (usize index = 0; index < count; ++index) {
        const Vec3d position(positionAt(index));
        if (position.z > limit) {
            continue;
        }

        low = found ? Vec2d(math::Min(low.x, position.x), math::Min(low.y, position.y))
                    : Vec2d(position.x, position.y);
        high = found ? Vec2d(math::Max(high.x, position.x), math::Max(high.y, position.y))
                     : Vec2d(position.x, position.y);
        found = true;
    }

    FoliageFootprint footprint;
    footprint.center = Vec2d((low.x + high.x) * 0.5, (low.y + high.y) * 0.5);
    const Vec2d half(high.x - footprint.center.x, high.y - footprint.center.y);
    footprint.radius = math::Sqrt(half.x * half.x + half.y * half.y);
    return footprint;
}

} // namespace

FoliageFootprint MeasureFoliageFootprint(Span<const Vec3> positions) noexcept {
    return MeasureFoliagePositions(positions.Size(),
                                   [positions](usize index) noexcept { return positions[index]; });
}

FoliageFootprint MeasureFoliageFootprint(const StaticMeshLodVertices& vertices) noexcept {
    return MeasureFoliagePositions(vertices.VertexCount(), [&vertices](usize index) noexcept {
        return vertices.Position(static_cast<uint32>(index));
    });
}

} // namespace rocks
