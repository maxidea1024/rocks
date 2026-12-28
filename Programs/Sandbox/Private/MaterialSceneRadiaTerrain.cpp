#include "MaterialSceneRadiaTerrain.h"

#include <Core/Math/MathUtility.h>

#include "MaterialSceneTerrainContent.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::RadiaShade;

// 떠 있는 지형의 가운데와 반변(cm)이다.
const Vec3d CanopyCenter(-12.0, 230.0, 150.0);
constexpr double CanopyHalf = 80.0;

// 수평면 위의 자리가 떠 있는 지형의 바깥으로 나간 거리다. 안쪽이면 음수다.
double OutsideCanopy(const Vec3d& position) noexcept {
    return math::Max(math::Abs(position.x - CanopyCenter.x),
                     math::Abs(position.y - CanopyCenter.y)) -
           CanopyHalf;
}

} // namespace

render::TerrainRenderDesc RadiaTerrainFloor(render::RenderHandle heightmap,
                                            Span<const render::RenderMaterialId> materials,
                                            Span<const uint8> lodToMaterial) noexcept {
    render::TerrainRenderDesc desc = TerrainSceneFlatDesc(heightmap, materials, lodToMaterial);
    const Vec3d half = radia_test::RadiaSceneHalfSize(radia_test::RadiaSceneFloor);
    const Vec3d center =
        radia_test::RadiaSceneTransform(radia_test::RadiaSceneFloor).GetTranslation() +
        Vec3d(0.0, 0.0, half.z);
    PlaceTerrainSceneFlat(center, 2.0 * half.x / TerrainSceneComponentQuads, desc);
    return desc;
}

render::TerrainRenderDesc RadiaTerrainCanopy(render::RenderHandle heightmap,
                                             Span<const render::RenderMaterialId> materials,
                                             Span<const uint8> lodToMaterial) noexcept {
    render::TerrainRenderDesc desc = TerrainSceneFlatDesc(heightmap, materials, lodToMaterial);
    desc.gridCoord = IntVec2(static_cast<int32>(TerrainSceneComponentGrid), 0);
    PlaceTerrainSceneFlat(CanopyCenter, 2.0 * CanopyHalf / TerrainSceneComponentQuads, desc);
    return desc;
}

RadiaShade RadiaTerrainCanopyShade(const Vec3d& position, double margin) noexcept {
    if (position.z >= CanopyCenter.z) {
        return RadiaShade::Lit;
    }

    const Vec3d toSun = radia_test::RadiaSceneToSun();
    const double outside =
        OutsideCanopy(position + toSun * ((CanopyCenter.z - position.z) / toSun.z));
    if (outside < -margin) {
        return RadiaShade::Shadow;
    }

    return outside < margin ? RadiaShade::Unknown : RadiaShade::Lit;
}

bool CrossesRadiaTerrainCanopy(const Vec3d& start, const Vec3d& direction, double distance,
                               double margin) noexcept {
    if (direction.z == 0.0) {
        return false;
    }

    const double along = (CanopyCenter.z - start.z) / direction.z;
    return along > 0.0 && along < distance && OutsideCanopy(start + direction * along) < margin;
}

} // namespace sandbox
