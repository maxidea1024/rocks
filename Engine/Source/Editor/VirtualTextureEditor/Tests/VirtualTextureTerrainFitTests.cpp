#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <VirtualTextureEditor/VirtualTextureTerrainFit.h>

// 볼륨의 texel을 지형의 정점에 맞추는 계산 시험이다(Docs/Design/VirtualTexture 9.1.1절).
namespace rocks::editor::virtual_texture_terrain_fit_tests_file {

namespace {

constexpr double TexelError = 1.0e-6;

RuntimeVirtualTextureValues ValuesOf(uint32 tileCountLog2) noexcept {
    RuntimeVirtualTextureValues values;
    values.tileCountLog2 = tileCountLog2;
    return values;
}

VirtualTextureTerrainGrid GridOf(const Vec2d& quadSize, IntVec2 quads) noexcept {
    return VirtualTextureTerrainGrid{
        .origin = Vec2d(0.0, 0.0), .quadSize = quadSize, .quadCount = quads};
}

// grid의 지형 전체를 덮는 상자다.
Box<double> BoundsOf(const VirtualTextureTerrainGrid& grid) noexcept {
    const Vec3d corner(grid.origin.x, grid.origin.y, -50.0);
    const Vec3d other(grid.origin.x + grid.quadSize.x * grid.quadCount.x,
                      grid.origin.y + grid.quadSize.y * grid.quadCount.y, 50.0);
    return Box<double>::Empty().ExpandedToInclude(corner).ExpandedToInclude(other);
}

// level 0의 실제 texel이다.
Vec2d TexelOf(const VirtualTextureTerrainFit& fit,
              const RuntimeVirtualTextureValues& values) noexcept {
    const IntVec2 tiles = RuntimeVirtualTextureTiles(values, fit.size.x, fit.size.y);
    const double side = static_cast<double>(static_cast<uint32>(values.tileSize));
    return Vec2d(fit.size.x / (tiles.x * side), fit.size.y / (tiles.y * side));
}

// 한 축의 모든 정점이 texel의 가운데에 오는지다.
bool AreVerticesCentered(double corner, double texel, double origin, double quad,
                         int32 quads) noexcept {
    for (int32 vertex = 0; vertex <= quads; ++vertex) {
        const double at = (origin + quad * vertex - corner) / texel - 0.5;
        if (math::Abs(at - math::Round(at)) > TexelError * math::Max(1.0, math::Abs(at))) {
            return false;
        }
    }

    return true;
}

bool IsFitted(const VirtualTextureTerrainFit& fit, const VirtualTextureTerrainGrid& grid,
              const RuntimeVirtualTextureValues& values) noexcept {
    const Vec2d texel = TexelOf(fit, values);
    return texel.x <= math::Abs(grid.quadSize.x) && texel.y <= math::Abs(grid.quadSize.y) &&
           AreVerticesCentered(fit.corner.x, texel.x, grid.origin.x, grid.quadSize.x,
                               grid.quadCount.x) &&
           AreVerticesCentered(fit.corner.y, texel.y, grid.origin.y, grid.quadSize.y,
                               grid.quadCount.y);
}

} // namespace

// 504칸은 512로 올리고 칸마다 128 texel을 쓴다. 볼륨은 지형보다 조금 크고 texel 반만큼 앞에서
// 시작한다.
TEST(VirtualTextureTerrainFit_CentersTexelsOnVertices) {
    const VirtualTextureTerrainGrid grid = GridOf(Vec2d(100.0, 100.0), IntVec2(504, 504));
    const RuntimeVirtualTextureValues values = ValuesOf(8);
    const VirtualTextureTerrainFit fit = FitVirtualTextureToTerrain(BoundsOf(grid), grid, values);
    CHECK(fit.coversBounds && fit.hasTexelPerVertex);
    CHECK(fit.size == Vec2d(51200.0, 51200.0));
    CHECK(fit.corner == Vec2d(-0.390625, -0.390625));
    CHECK(IsFitted(fit, grid, values));

    // 타일이 2^16개인 adaptive도 같다. 칸마다 32768 texel이다.
    RuntimeVirtualTextureValues adaptive = ValuesOf(16);
    adaptive.isAdaptive = true;
    const VirtualTextureTerrainFit fine =
        FitVirtualTextureToTerrain(BoundsOf(grid), grid, adaptive);
    CHECK(fine.coversBounds && fine.hasTexelPerVertex);
    CHECK(fine.size == Vec2d(51200.0, 51200.0));
    CHECK(IsFitted(fine, grid, adaptive));
}

// 지형의 칸 수가 2의 거듭제곱이면 구석을 내린 만큼 끝이 모자란다. 그때는 두 배로 키운다.
TEST(VirtualTextureTerrainFit_GrowsWhenTheSnappedCornerLeavesAGap) {
    const VirtualTextureTerrainGrid grid = GridOf(Vec2d(100.0, 100.0), IntVec2(512, 256));
    const RuntimeVirtualTextureValues values = ValuesOf(8);
    const VirtualTextureTerrainFit fit = FitVirtualTextureToTerrain(BoundsOf(grid), grid, values);
    CHECK(fit.coversBounds && fit.hasTexelPerVertex);
    CHECK(fit.size == Vec2d(102400.0, 102400.0));
    CHECK(IsFitted(fit, grid, values));
}

// 넓힌 상자도 덮는다. 배수는 두 축이 함께 쓴다.
TEST(VirtualTextureTerrainFit_CoversExpandedBounds) {
    const VirtualTextureTerrainGrid grid = GridOf(Vec2d(100.0, 100.0), IntVec2(504, 126));
    const RuntimeVirtualTextureValues values = ValuesOf(8);
    const Box<double> bounds = BoundsOf(grid).ExpandedBy(Vec3d::Splat(60000.0));
    const VirtualTextureTerrainFit fit = FitVirtualTextureToTerrain(bounds, grid, values);
    CHECK(fit.coversBounds && fit.hasTexelPerVertex);
    CHECK(fit.size == Vec2d(204800.0, 204800.0));
    CHECK(fit.corner.x <= bounds.min.x && fit.corner.x + fit.size.x >= bounds.max.x);
    CHECK(fit.corner.y <= bounds.min.y && fit.corner.y + fit.size.y >= bounds.max.y);
    CHECK(IsFitted(fit, grid, values));
}

// texel이 모자라면 정점마다 texel 하나인 볼륨까지만 키우고, 다 덮지 못했음을 알린다.
TEST(VirtualTextureTerrainFit_StopsAtOneTexelPerVertex) {
    const VirtualTextureTerrainGrid grid = GridOf(Vec2d(100.0, 100.0), IntVec2(504, 504));
    const RuntimeVirtualTextureValues few = ValuesOf(0);
    const VirtualTextureTerrainFit small = FitVirtualTextureToTerrain(BoundsOf(grid), grid, few);
    CHECK(!small.coversBounds && small.hasTexelPerVertex);
    CHECK(small.size == Vec2d(25600.0, 25600.0));
    CHECK(IsFitted(small, grid, few));

    // 배수의 상한(4)까지 가도 넓힌 상자에 모자란다.
    const RuntimeVirtualTextureValues more = ValuesOf(3);
    const Box<double> bounds = BoundsOf(grid).ExpandedBy(Vec3d::Splat(100000.0));
    const VirtualTextureTerrainFit capped = FitVirtualTextureToTerrain(bounds, grid, more);
    CHECK(!capped.coversBounds && capped.hasTexelPerVertex);
    CHECK(capped.size == Vec2d(204800.0, 204800.0));
    CHECK(IsFitted(capped, grid, more));
}

// 두 축의 배율이 다르면 짧은 축의 타일이 줄어 texel이 커진다. 그래도 모든 정점이 가운데에 온다.
TEST(VirtualTextureTerrainFit_StretchedTerrains) {
    for (const double ratio : {1.3, 2.0, 3.0, 11.0}) {
        for (const bool isWide : {true, false}) {
            const Vec2d quad = isWide ? Vec2d(100.0 * ratio, 100.0) : Vec2d(100.0, 100.0 * ratio);
            const VirtualTextureTerrainGrid grid = GridOf(quad, IntVec2(504, 252));
            const RuntimeVirtualTextureValues values = ValuesOf(8);
            const VirtualTextureTerrainFit fit =
                FitVirtualTextureToTerrain(BoundsOf(grid), grid, values);
            CHECK(fit.coversBounds && fit.hasTexelPerVertex);
            CHECK(IsFitted(fit, grid, values));
        }
    }
}

// 짧은 축의 texel이 칸보다 커지면 정점을 건너뛴다. 처음부터 그러면 그 볼륨을 주고 알린다.
TEST(VirtualTextureTerrainFit_ReportsSkippedVertices) {
    const VirtualTextureTerrainGrid grid = GridOf(Vec2d(200.0, 100.0), IntVec2(504, 504));
    const VirtualTextureTerrainFit fit =
        FitVirtualTextureToTerrain(BoundsOf(grid), grid, ValuesOf(1));
    CHECK(!fit.hasTexelPerVertex);
    CHECK(fit.size == Vec2d(102400.0, 51200.0));

    // texel이 칸마다 둘이면 긴 축은 둘, 짧은 축은 하나다. 더 키우지 못한다.
    const RuntimeVirtualTextureValues values = ValuesOf(2);
    const Box<double> bounds = BoundsOf(grid).ExpandedBy(Vec3d::Splat(40000.0));
    const VirtualTextureTerrainFit held = FitVirtualTextureToTerrain(bounds, grid, values);
    CHECK(held.hasTexelPerVertex && !held.coversBounds);
    CHECK(held.size == Vec2d(102400.0, 51200.0));
    CHECK(IsFitted(held, grid, values));
}

// 상자가 격자선에 딱 걸려 반올림이 흔들려도 구석은 같다. 뒤집힌 배율과 멀리 놓인 원점도 맞는다.
TEST(VirtualTextureTerrainFit_IsStable) {
    VirtualTextureTerrainGrid grid = GridOf(Vec2d(100.0, 100.0), IntVec2(504, 504));
    const RuntimeVirtualTextureValues values = ValuesOf(8);
    Box<double> bounds = BoundsOf(grid);
    bounds.min.x = -0.390625;
    const VirtualTextureTerrainFit fit = FitVirtualTextureToTerrain(bounds, grid, values);
    for (const double noise : {-1.0e-7, 1.0e-7}) {
        Box<double> moved = bounds;
        moved.min.x += noise;
        CHECK(FitVirtualTextureToTerrain(moved, grid, values).corner == fit.corner);
    }

    grid.origin = Vec2d(-1234567.5, 7654321.25);
    grid.quadSize = Vec2d(-100.0, 250.0);
    const VirtualTextureTerrainFit distant =
        FitVirtualTextureToTerrain(BoundsOf(grid), grid, values);
    CHECK(distant.coversBounds && distant.hasTexelPerVertex);
    CHECK(IsFitted(distant, grid, values));
}

} // namespace rocks::editor::virtual_texture_terrain_fit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
