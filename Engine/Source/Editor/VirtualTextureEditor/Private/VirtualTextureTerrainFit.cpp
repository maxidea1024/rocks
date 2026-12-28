// 볼륨의 texel을 지형의 정점에 맞추는 계산(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <VirtualTextureEditor/VirtualTextureTerrainFit.h>

namespace rocks::editor {

namespace {

// 구석을 격자로 내릴 때와 덮는지 볼 때의 허용치다(texel). 없으면 반올림 오차로 누를 때마다 구석이
// 한 texel씩 오갈 수 있다.
constexpr double TerrainFitTolerance = 1.0e-4;

double TerrainFitPowerOfTwo(int32 count) noexcept {
    double power = 1.0;
    while (power < static_cast<double>(count)) {
        power *= 2.0;
    }

    return power;
}

struct TerrainFitAxis {
    double corner = 0.0;
    bool covers = false;
};

// 구석을 정점에서 texel 반만큼 떨어진 격자로 내린다.
TerrainFitAxis PlaceTerrainFitAxis(double boundsMin, double boundsMax, double origin, double texel,
                                   double size) noexcept {
    const double lattice = origin - texel * 0.5;
    const double steps = math::Floor((boundsMin - lattice) / texel + TerrainFitTolerance);
    TerrainFitAxis axis;
    axis.corner = lattice + steps * texel;
    axis.covers = axis.corner + size >= boundsMax - texel * TerrainFitTolerance;
    return axis;
}

} // namespace

VirtualTextureTerrainFit
FitVirtualTextureToTerrain(const Box<double>& bounds, const VirtualTextureTerrainGrid& grid,
                           const RuntimeVirtualTextureValues& values) noexcept {
    const Vec2d quad(math::Abs(grid.quadSize.x), math::Abs(grid.quadSize.y));
    ROCKS_ASSERT(quad.x > 0.0 && quad.y > 0.0);
    ROCKS_ASSERT(grid.quadCount.x > 0 && grid.quadCount.y > 0);

    const double tileTexels = static_cast<double>(static_cast<uint32>(values.tileSize));
    const double texels = static_cast<double>(int64{1} << values.tileCountLog2) * tileTexels;
    const double quads = TerrainFitPowerOfTwo(math::Max(grid.quadCount.x, grid.quadCount.y));
    const double texelsPerQuad = math::Max(texels / quads, 1.0);
    VirtualTextureTerrainFit best;
    for (double multiple = 1.0; multiple <= texelsPerQuad; multiple *= 2.0) {
        VirtualTextureTerrainFit fit;
        fit.size = quad * (texels / texelsPerQuad * multiple);
        // 볼륨이 길쭉하면 짧은 축의 타일이 줄고 그 축의 texel이 커진다. 그래서 실제 타일 수로 센다.
        const IntVec2 tiles = RuntimeVirtualTextureTiles(values, fit.size.x, fit.size.y);
        const Vec2d texel(fit.size.x / (static_cast<double>(tiles.x) * tileTexels),
                          fit.size.y / (static_cast<double>(tiles.y) * tileTexels));
        fit.hasTexelPerVertex = texel.x <= quad.x && texel.y <= quad.y;
        if (multiple > 1.0 && !fit.hasTexelPerVertex) {
            break;
        }

        const TerrainFitAxis x =
            PlaceTerrainFitAxis(bounds.min.x, bounds.max.x, grid.origin.x, texel.x, fit.size.x);
        const TerrainFitAxis y =
            PlaceTerrainFitAxis(bounds.min.y, bounds.max.y, grid.origin.y, texel.y, fit.size.y);
        fit.corner = Vec2d(x.corner, y.corner);
        fit.coversBounds = x.covers && y.covers;
        best = fit;
        if (fit.coversBounds || !fit.hasTexelPerVertex) {
            break;
        }
    }

    return best;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
