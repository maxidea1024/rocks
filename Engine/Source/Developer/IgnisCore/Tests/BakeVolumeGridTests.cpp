// 볼륨 라이트맵 격자 시험(Docs/Design/Ignis 14.18.3·14.18.10절): 손으로 푼 차원, 먼 원점, 색인
// 상한에서 셀이 커지는지, 범위의 끝이 볼륨 안에 드는지, 어긋난 격자가 바닥과 겹치지 않는지를 본다.
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_volume_grid_tests_file {

namespace {

constexpr double Offset = 0.381966;
constexpr double Tolerance = 1.0e-6;

bool IsNear(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

BakeVolumeGrid GridOf(const Vec3d& low, const Vec3d& high, const Vec3d& origin,
                      double cellSize) noexcept {
    BakeVolumeGrid grid;
    RunDeterministicBody(
        [&]() noexcept { grid = MakeBakeVolumeGrid(low, high, origin, cellSize); });
    return grid;
}

} // namespace

TEST(BakeVolumeGrid_MatchesHandValues) {
    const BakeVolumeGrid grid = GridOf(Vec3d(), Vec3d(100.0, 3300.0, 10.0), Vec3d(), 50.0);
    // 0보다 낮은 첫 격자점은 −50 + 19.0983이다.
    CHECK((grid.first == BakeVolumeGridPoint{-1, -1, -1}));
    CHECK(IsNear(grid.minimum.x, 50.0 * Offset - 50.0));
    CHECK(grid.cellSize == 50.0);
    // y는 표본 67개가 있어야 하고, 벽돌 하나의 64칸에서 쓸 수 있는 것은 63.36칸이다.
    CHECK(grid.topBricks == IntVec3(1, 2, 1));
    CHECK(grid.IndexCells() == IntVec3(16, 32, 16));
    CHECK(IsNear(grid.Maximum().x, grid.minimum.x + 64.0 * 50.0));
    CHECK((grid.GridPointAt(IntVec3(3, 0, 64)) == BakeVolumeGridPoint{2, -1, 63}));
}

TEST(BakeVolumeGrid_KeepsWorldPointsWhenTheRangeMoves) {
    // 원점이 바뀌어도 같은 번호는 같은 world 자리다.
    const Vec3d worldLow(1.0e7 - 40.0, -2.0e7 + 7.0, 330.0);
    const Vec3d worldHigh = worldLow + Vec3d(500.0, 500.0, 500.0);
    const Vec3d origins[] = {Vec3d(), Vec3d(1.0e7, -2.0e7, 0.0), Vec3d(1.0e7 + 123.0, 9.0, -77.0)};
    for (const Vec3d& origin : origins) {
        const BakeVolumeGrid grid = GridOf(worldLow - origin, worldHigh - origin, origin, 200.0);
        CHECK((grid.first == BakeVolumeGridPoint{49999, -100001, 1}));
        const Vec3d world = grid.PointAt(IntVec3(1, 2, 3)) + origin;
        CHECK(IsNear(world.x, (50000.0 + Offset) * 200.0));
        CHECK(IsNear(world.y, (-99999.0 + Offset) * 200.0));
        CHECK(IsNear(world.z, (4.0 + Offset) * 200.0));
    }
}

TEST(BakeVolumeGrid_GrowsAtTheIndexLimit) {
    // 축마다 가장 거친 벽돌 16개까지다(16³ × 16³ = 2²⁴칸).
    const BakeVolumeGrid fits = GridOf(Vec3d(), Vec3d(1000.0, 1000.0, 1000.0), Vec3d(), 1.0);
    CHECK((fits.cellSize == 1.0 && fits.topBricks == IntVec3(16, 16, 16)));

    const BakeVolumeGrid grown = GridOf(Vec3d(), Vec3d(1020.0, 1000.0, 1000.0), Vec3d(), 1.0);
    CHECK((grown.cellSize == 2.0 && grown.topBricks == IntVec3(9, 8, 8)));

    // 한 축만 길면 다른 축이 남긴 몫을 쓴다.
    const BakeVolumeGrid flat = GridOf(Vec3d(), Vec3d(60000.0, 100.0, 10.0), Vec3d(), 1.0);
    CHECK(flat.cellSize == 1.0);
}

TEST(BakeVolumeGrid_CoversTheRange) {
    constexpr uint32 CaseCount = 256;
    constexpr double UsableFraction = 0.99;
    RandomStream random(20);
    const auto between = [&](double low, double high) noexcept {
        return low + (high - low) * random.NextDouble01();
    };

    for (uint32 index = 0; index < CaseCount; ++index) {
        Vec3d low;
        low.x = between(-5000.0, 5000.0);
        low.y = between(-5000.0, 5000.0);
        low.z = between(-5000.0, 5000.0);
        Vec3d high = low;
        high.x += between(0.0, 9000.0);
        high.y += between(0.0, 300.0);
        high.z += between(0.0, 30.0);
        const Vec3d origin(between(-900.0, 900.0), 0.0, 12345.0);
        const BakeVolumeGrid grid = GridOf(low, high, origin, between(10.0, 400.0));
        const Vec3d size = grid.Maximum() - grid.minimum;
        CHECK((grid.minimum.x <= low.x && grid.minimum.y <= low.y && grid.minimum.z <= low.z));
        CHECK(low.x - grid.minimum.x < grid.cellSize + Tolerance);
        CHECK((high.x - grid.minimum.x) <= size.x * UsableFraction);
        CHECK((high.y - grid.minimum.y) <= size.y * UsableFraction);
        CHECK((high.z - grid.minimum.z) <= size.z * UsableFraction);
    }
}

TEST(BakeVolumeGrid_AvoidsBuildingPlanes) {
    // 바닥과 벽은 대개 10 cm 배수에 있다. 표본 평면이 거기서 떨어져 있어야 한다.
    constexpr double PlaneSpacing = 10.0;
    constexpr double MinimumGap = 0.5;
    const double cellSizes[] = {10.0, 20.0, 50.0, 100.0, 200.0, 400.0};
    for (const double cellSize : cellSizes) {
        const BakeVolumeGrid grid =
            GridOf(Vec3d(), Vec3d(1000.0, 1000.0, 1000.0), Vec3d(300.0, 0.0, 0.0), cellSize);
        for (int32 step = 0; step < 32; ++step) {
            const double world = grid.PointAt(IntVec3(step, 0, 0)).x + 300.0;
            const double cell = world / PlaneSpacing;
            const double gap = math::Abs(cell - math::Floor(cell + 0.5)) * PlaneSpacing;
            CHECK(gap > MinimumGap);
        }
    }
}

// 장면 원점이 달라도 같은 격자의 world 자리는 bit까지 같다. 원점을 더해 되돌리면 그렇지 않다.
TEST(BakeVolumeGrid_WorldPointsIgnoreTheOrigin) {
    RandomStream random(29);
    constexpr double CellSize = 33.3;
    const Vec3d low(-1000.7, 250.1, 99.9);
    const Vec3d high(4000.0, 900.0, 700.0);
    const BakeVolumeGrid base = GridOf(low, high, Vec3d(), CellSize);
    const Vec3d expected = BakeVolumeWorldPoint(base.first, base.cellSize);
    CHECK(IsNear(expected.x, base.minimum.x));
    CHECK(IsNear(expected.z, base.minimum.z));
    uint32 shifted = 0;
    for (uint32 item = 0; item < 64; ++item) {
        const double x = random.NextDouble01() * 1.0e5;
        const double y = random.NextDouble01() * 1.0e5;
        const double z = random.NextDouble01() * 1.0e5;
        const Vec3d origin(x, y, z);
        const BakeVolumeGrid grid = GridOf(low - origin, high - origin, origin, CellSize);
        REQUIRE((grid.first == base.first && grid.topBricks == base.topBricks));
        CHECK(BakeVolumeWorldPoint(grid.first, grid.cellSize) == expected);
        shifted += grid.minimum + origin == expected ? 0 : 1;
    }

    CHECK(shifted > 0);
}

TEST(BakeVolumeGrid_SeedsDependOnPointAndSalt) {
    const BakeVolumeGridPoint point{-3, 7, 11};
    const uint32 seed = BakeVolumePointSeed(1, point, 0);
    CHECK(seed == BakeVolumePointSeed(1, point, 0));
    CHECK(seed != BakeVolumePointSeed(1, point, 1));
    CHECK(seed != BakeVolumePointSeed(2, point, 0));
    CHECK(seed != BakeVolumePointSeed(1, BakeVolumeGridPoint{3, 7, 11}, 0));
    CHECK(seed != BakeVolumePointSeed(1, BakeVolumeGridPoint{7, -3, 11}, 0));
    // 상위 32 bit도 섞는다.
    CHECK(seed != BakeVolumePointSeed(1, BakeVolumeGridPoint{-3, 7, 11 + (int64{1} << 32)}, 0));
}

} // namespace rocks::ignis::test::bake_volume_grid_tests_file
