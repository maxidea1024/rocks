#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RadiaShadowGrid.h>
#include <Renderer/RenderLightTable.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <Shared/RadiaShadowLayout.h>
#include <TestSupport/Test.h>

// surface cache 그림자 격자(Docs/Design/Renderer 37.5i절)의 시험이다: 타일 수와 축, 타일 판정,
// 자리 찾기, 버퍼 크기, 광원 고르기.
using namespace rocks;
using namespace rocks::render;

namespace radia_shadow_grid_tests_file {

const Vec3d LightDirections[] = {Vec3d(0.0, 0.0, 1.0), Vec3d(1.0, 0.0, 0.0), Vec3d(0.3, -0.5, 0.8),
                                 Vec3d(-0.7, 0.2, 0.1)};

// 상자 하나의 거리장 객체 행이다. 상자 공간 [-1, 1]을 half(cm)로 늘리고 돌린다.
struct BoxRow {
    BoxRow(const Vec3d& centerIn, const Vec3d& half, const Rotator<double>& rotation) noexcept
        : center(centerIn) {
        const Quatd turn = rotation.ToQuaternion();
        axes[0] = turn.RotateVector(Vec3d(half.x, 0.0, 0.0));
        axes[1] = turn.RotateVector(Vec3d(0.0, half.y, 0.0));
        axes[2] = turn.RotateVector(Vec3d(0.0, 0.0, half.z));
        // 상위와 하위로 나눈 중심이다.
        const Vec3d low(0.25, -0.5, 0.75);
        const Vec3d high = center - low;
        rows[DistanceFieldObjectCenterHigh] = {static_cast<float>(high.x),
                                               static_cast<float>(high.y),
                                               static_cast<float>(high.z), 0.0f};
        for (uint32 axis = 0; axis < 3; ++axis) {
            rows[DistanceFieldObjectVolumeToWorld + axis] = {
                static_cast<float>(axes[0][axis]), static_cast<float>(axes[1][axis]),
                static_cast<float>(axes[2][axis]), static_cast<float>(low[axis])};
        }

        rows[DistanceFieldObjectVolumeExtent] = {1.0f, 1.0f, 1.0f, 0.0f};
    }

    Span<const shader::ShaderFloat4> View() const noexcept {
        return Span<const shader::ShaderFloat4>(rows, DistanceFieldObjectFloat4Count);
    }

    Vec3d ToWorld(double x, double y, double z) const noexcept {
        return center + axes[0] * x + axes[1] * y + axes[2] * z;
    }

    Vec3d center;
    Vec3d axes[3];
    shader::ShaderFloat4 rows[DistanceFieldObjectFloat4Count] = {};
};

TEST(RadiaShadowGrid_TileCountsAndAxes) {
    const struct {
        double radius;
        float tileSize;
        uint32 tiles;
    } cases[] = {{1000.0, 200.0f, 64},    {12'599.0, 200.0f, 64}, {12'800.0, 200.0f, 128},
                 {40'000.0, 200.0f, 256}, {1.0e7, 200.0f, 256},   {1.0e7, 100'000.0f, 128}};
    for (const auto& entry : cases) {
        const RadiaShadowGrid grid =
            MakeRadiaShadowGrid(Vec3d(0.0, 0.0, 2.0), entry.radius, entry.tileSize);
        CHECK(grid.tilesPerSide == entry.tiles && grid.radius == entry.radius);
        CHECK(grid.TileCount() == entry.tiles * entry.tiles);
    }

    for (const Vec3d& light : LightDirections) {
        const RadiaShadowGrid grid = MakeRadiaShadowGrid(light, 1000.0, 200.0f);
        CHECK(math::Abs(grid.axisX.Length() - 1.0) < 1.0e-12);
        CHECK(math::Abs(grid.axisY.Length() - 1.0) < 1.0e-12);
        CHECK(math::Abs(Dot(grid.toLight, light) - light.Length()) < 1.0e-12);
        CHECK(math::Abs(Dot(grid.axisX, grid.axisY)) < 1.0e-12);
        CHECK(math::Abs(Dot(grid.axisX, grid.toLight)) < 1.0e-12);
        CHECK(math::Abs(Dot(grid.axisY, grid.toLight)) < 1.0e-12);
    }
}

// 상자를 촘촘히 표본한 자리가 드는 타일은 모두 걸친다고 하고, 표본에서 먼 타일은 걸치지 않는다고
// 한다. 8×8 묶음의 판정은 그 안의 타일을 빠뜨리지 않는다.
TEST(RadiaShadowGrid_TilesUnderABoxTouchIt) {
    SystemAllocator allocator;
    const Vec3d camera(5000.0, -3000.0, 200.0);
    const BoxRow boxes[] = {{camera + Vec3d(120.0, -80.0, 40.0), Vec3d(200.0, 40.0, 90.0),
                             Rotator<double>(0.0, 0.0, 0.0)},
                            {camera + Vec3d(-300.0, 150.0, 500.0), Vec3d(250.0, 5.0, 120.0),
                             Rotator<double>(35.0, 20.0, -50.0)},
                            // 격자 밖으로 걸친다.
                            {camera + Vec3d(900.0, 900.0, 0.0), Vec3d(300.0, 60.0, 30.0),
                             Rotator<double>(-10.0, 75.0, 5.0)}};
    constexpr int32 Samples = 16;
    for (const Vec3d& light : LightDirections) {
        const RadiaShadowGrid grid = MakeRadiaShadowGrid(light, 1000.0, 200.0f);
        const double tileSize = 2.0 * grid.radius / grid.tilesPerSide;
        for (const BoxRow& row : boxes) {
            const RadiaShadowBox box = ProjectRadiaShadowBox(grid, row.View(), camera);
            const Vec3d expected = row.center - camera;
            CHECK(math::Abs(box.center.x - Dot(grid.axisX, expected)) < 1.0e-2);
            CHECK(math::Abs(box.center.z - Dot(grid.toLight, expected)) < 1.0e-2);

            Array<Vec3d> points(allocator);
            Array<uint8> covered(allocator);
            REQUIRE(covered.TryResize(grid.TileCount()));
            for (int32 z = -Samples; z <= Samples; ++z) {
                for (int32 y = -Samples; y <= Samples; ++y) {
                    for (int32 x = -Samples; x <= Samples; ++x) {
                        const Vec3d relative = row.ToWorld(x / static_cast<double>(Samples),
                                                           y / static_cast<double>(Samples),
                                                           z / static_cast<double>(Samples)) -
                                               camera;
                        uint32 tile = 0;
                        if (FindRadiaShadowTile(grid, relative, tile)) {
                            covered[tile] = 1;
                        }

                        // 겉면의 표본만 거리를 잰다(그림자는 겉면의 그림자와 같다).
                        const bool surface = math::Abs(x) == Samples || math::Abs(y) == Samples ||
                                             math::Abs(z) == Samples;
                        if (surface) {
                            REQUIRE(points.TryPushBack(relative));
                        }
                    }
                }
            }

            // 표본 간격의 반과 타일 대각선의 반을 더한 거리다.
            const double reach = tileSize * 0.75 + (row.axes[0].Length() + row.axes[1].Length() +
                                                    row.axes[2].Length()) *
                                                       (0.5 / Samples);
            uint32 missed = 0;
            uint32 missedBlocks = 0;
            uint32 tooFar = 0;
            uint32 touched = 0;
            for (uint32 tile = 0; tile < grid.TileCount(); ++tile) {
                const uint32 tileX = tile % grid.tilesPerSide;
                const uint32 tileY = tile / grid.tilesPerSide;
                const bool touches = RadiaShadowTilesTouch(grid, box, tileX, tileY, 1);
                missed += covered[tile] != 0 && !touches ? 1u : 0u;
                if (!touches) {
                    continue;
                }

                ++touched;
                const uint32 blockX = tileX / RadiaShadowBlockTiles * RadiaShadowBlockTiles;
                const uint32 blockY = tileY / RadiaShadowBlockTiles * RadiaShadowBlockTiles;
                missedBlocks +=
                    RadiaShadowTilesTouch(grid, box, blockX, blockY, RadiaShadowBlockTiles) ? 0u
                                                                                            : 1u;
                const double centerX = (tileX + 0.5) * tileSize - grid.radius;
                const double centerY = (tileY + 0.5) * tileSize - grid.radius;
                double nearest = 1.0e30;
                for (const Vec3d& point : points) {
                    const double deltaX = Dot(grid.axisX, point) - centerX;
                    const double deltaY = Dot(grid.axisY, point) - centerY;
                    nearest = math::Min(nearest, deltaX * deltaX + deltaY * deltaY);
                }

                tooFar += nearest > reach * reach ? 1u : 0u;
            }

            CHECK(touched > 0);
            CHECK(missed == 0 && missedBlocks == 0 && tooFar == 0);
        }
    }
}

TEST(RadiaShadowGrid_FindsTheTileOfAPosition) {
    RadiaShadowGrid grid = MakeRadiaShadowGrid(Vec3d(0.0, 0.0, 1.0), 640.0, 200.0f);
    REQUIRE(grid.tilesPerSide == 64);
    grid.firstTile = 1000;
    const auto at = [&](double x, double y, double z) noexcept {
        return grid.axisX * x + grid.axisY * y + grid.toLight * z;
    };
    uint32 tile = 0;
    REQUIRE(FindRadiaShadowTile(grid, at(-639.0, -639.0, 0.0), tile));
    CHECK(tile == 1000);
    REQUIRE(FindRadiaShadowTile(grid, at(5.0, 25.0, 0.0), tile));
    CHECK(tile == 1000 + 33 * 64 + 32);
    REQUIRE(FindRadiaShadowTile(grid, at(639.0, 639.0, 0.0), tile));
    CHECK(tile == 1000 + 64 * 64 - 1);
    // 광원 쪽으로는 끝이 없고, 반대쪽은 반 크기까지다.
    CHECK(FindRadiaShadowTile(grid, at(0.0, 0.0, 1.0e6), tile));
    CHECK(FindRadiaShadowTile(grid, at(0.0, 0.0, -639.0), tile));
    CHECK(!FindRadiaShadowTile(grid, at(0.0, 0.0, -641.0), tile));
    CHECK(!FindRadiaShadowTile(grid, at(641.0, 0.0, 0.0), tile));
    CHECK(!FindRadiaShadowTile(grid, at(0.0, -641.0, 0.0), tile));
}

TEST(RadiaShadowGrid_Capacity) {
    RadiaShadowGrid grids[2];
    grids[0].tilesPerSide = 64;
    grids[1].tilesPerSide = 128;
    const Span<const RadiaShadowGrid> view(grids, 2);
    const RadiaShadowCapacity usual = RadiaShadowCapacityOf(view, 1000, 128);
    CHECK(usual.tiles == 64 * 64 + 128 * 128);
    CHECK(usual.blocks == (4 * 1000 + 16'384) * 2);
    CHECK(usual.listed == usual.blocks * 64);
    CHECK(RadiaShadowCapacityOf(view, 1000, 1).listed == usual.tiles);
    // 객체가 아주 많아도 버퍼 크기에 끝이 있다.
    const RadiaShadowCapacity huge = RadiaShadowCapacityOf(view, 0xFFFF'FFFFu, 1u << 20);
    CHECK(huge.blocks == 1u << 22 && huge.listed == 1u << 25);
}

TEST(RadiaShadowGrid_BuildsOneForEachShadowingSun) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    Array<RenderLightAdd> adds(allocator);
    // 1은 그림자가 없고, 3은 간접광에 들지 않는다. 나머지 여섯 가운데 넷만 격자를 받는다.
    for (uint32 index = 0; index < 8; ++index) {
        RenderLightAdd add{RenderLightId{SlotHandle{index, 1}}, RenderLightDesc{}};
        add.desc.kind = RenderLightKind::Directional;
        const double angle = 0.1 * index;
        add.desc.direction = Vec3d(math::Sin(angle), 0.0, math::Cos(angle));
        add.desc.tangent = Vec3d(0.0, 1.0, 0.0);
        add.desc.color = Vec3d(1.0, 1.0, 1.0);
        add.desc.castShadows = index != 1;
        add.desc.indirectLightingScale = index == 3 ? 0.0f : 1.0f;
        REQUIRE(adds.TryPushBack(add));
    }

    SceneChangeList changes;
    changes.lightAdds = adds.View();
    REQUIRE(table.Reserve(changes));
    table.Apply(changes);

    const uint32 directional[] = {0, 1, 2, 3, 4, 5, 6, 7};
    RadiaLightingSettings settings;
    RadiaShadowGrids grids;
    BuildRadiaShadowGrids(table, directional, settings, 1000.0, grids);
    REQUIRE(grids.count == RadiaShadowGrids::MaxGrids && grids.View().Size() == 4);
    const uint32 lights[] = {0, 2, 4, 5};
    for (uint32 index = 0; index < 4; ++index) {
        const RadiaShadowGrid& grid = grids.grids[index];
        CHECK(grid.light == lights[index] && grid.firstTile == index * 64 * 64);
        CHECK(math::Abs(grid.radius - 1000.0 * math::Sqrt(3.0)) < 1.0e-6);
        CHECK(Dot(grid.toLight, table.Desc(lights[index]).direction) > 0.99);
    }

    shader::ShaderFloat4 rows[RadiaShadowGridFloat4Count];
    PackRadiaShadowGrid(grids.grids[2], rows);
    CHECK(rows[RadiaShadowGridAxisX].w == static_cast<float>(grids.grids[2].radius));
    CHECK(rows[RadiaShadowGridAxisY].w == 64.0f);
    CHECK(rows[RadiaShadowGridToLight].x == static_cast<float>(grids.grids[2].toLight.x) &&
          rows[RadiaShadowGridToLight].w == 2.0f * 64.0f * 64.0f);
    CHECK(rows[RadiaShadowGridLight].x == 4.0f);

    settings.meshDistanceFields = false;
    BuildRadiaShadowGrids(table, directional, settings, 1000.0, grids);
    CHECK(grids.count == 0);
}

} // namespace radia_shadow_grid_tests_file
