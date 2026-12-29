#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetInterestGrid.h>

// 격자가 놓치는 것이 없고 같은 것을 두 번 주지 않는지 본다(Docs/Design/GameNetworking 7.14절).
namespace rocks::net::test {
namespace net_interest_grid_tests_file {

constexpr double Keep = NetInterestKeepScale;

uint32 TimesFound(const NetInterestGrid& grid, const Vec3d& view, uint32 index) noexcept {
    uint32 times = 0;
    grid.VisitAround(view, [&](uint32 found) noexcept { times += found == index ? 1 : 0; });
    return times;
}

TEST(NetInterestGrid_FindsAtTheOuterEdge) {
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(4));
    // 칸의 모서리, 음의 좌표, 0의 양쪽, 아주 먼 자리다.
    for (const double origin : {0.0, 20'000.0, -20'000.0, 19'999.999, -0.001, 1.0e9, -1.0e9}) {
        for (const double reach : {0.0, 1.0, 17.7, 15'000.0, 18'181.8, 18'181.9, 1.0e6, 3.0e8}) {
            const Vec3d center{origin, -origin, 50.0};
            (void)grid.Place(1, center, reach);
            CHECK(grid.ReachOf(1) == reach);
            const double edge = reach * Keep;
            CHECK(TimesFound(grid, center, 1) == 1);
            CHECK(TimesFound(grid, center + Vec3d{edge, 0.0, 0.0}, 1) == 1);
            CHECK(TimesFound(grid, center - Vec3d{edge, 0.0, 0.0}, 1) == 1);
            CHECK(TimesFound(grid, center + Vec3d{0.0, edge, 0.0}, 1) == 1);
            CHECK(TimesFound(grid, center - Vec3d{0.0, edge, 0.0}, 1) == 1);
            // 높이는 칸을 정하지 않는다.
            CHECK(TimesFound(grid, center + Vec3d{0.0, 0.0, edge}, 1) == 1);
        }
    }
}

TEST(NetInterestGrid_ExtremePlacesAndSizes) {
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(8));
    for (const double origin : {1.0e15, -1.0e15, 1.0e300, -1.0e300}) {
        const Vec3d center{origin, origin, origin};
        (void)grid.Place(1, center, 15'000.0);
        CHECK(TimesFound(grid, center, 1) == 1);
        CHECK(TimesFound(grid, center + Vec3d{16'500.0, 0.0, 0.0}, 1) == 1);
    }

    // 가장 큰 칸보다 크면 줄인다. 줄인 것 안에서는 어디서도 찾는다.
    (void)grid.Place(2, Vec3d{}, 1.0e300);
    const double largest = grid.ReachOf(2);
    CHECK(largest > 1.0e10);
    CHECK(TimesFound(grid, Vec3d{largest * Keep, 0.0, 0.0}, 2) == 1);
    CHECK(TimesFound(grid, Vec3d{0.0, -largest * Keep, 0.0}, 2) == 1);
    CHECK(grid.CountIn(NetInterestGrid::LayerCount - 1) == 1);

    // 반경이 1.05배만큼 커서 한 층 위로 가는 곳의 양쪽이다.
    (void)grid.Place(3, Vec3d{}, largest / 2.0 * 1.05);
    CHECK(TimesFound(grid, Vec3d{grid.ReachOf(3) * Keep, 0.0, 0.0}, 3) == 1);
    CHECK(grid.CountIn(NetInterestGrid::LayerCount - 1) == 2);
}

TEST(NetInterestGrid_PlaceSaysWhetherTheCellChanged) {
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(3));
    CHECK(grid.Place(1, Vec3d{100.0, 100.0, 0.0}, 15'000.0));
    CHECK(!grid.Place(1, Vec3d{19'000.0, 100.0, 0.0}, 15'000.0));
    CHECK((grid.CenterOf(1) == Vec3d{19'000.0, 100.0, 0.0}));
    CHECK(grid.Place(1, Vec3d{21'000.0, 100.0, 0.0}, 15'000.0));
    CHECK(!grid.Place(1, Vec3d{21'000.0, 100.0, 0.0}, 14'000.0));
    CHECK(grid.ReachOf(1) == 14'000.0);
    CHECK(grid.Place(1, Vec3d{21'000.0, 100.0, 0.0}, 25'000.0));

    CHECK((grid.Contains(1) && !grid.IsEverywhere(1) && !grid.Contains(2)));
    grid.PlaceEverywhere(2);
    grid.PlaceEverywhere(2);
    uint32 everywhere = 0;
    grid.VisitEverywhere([&](uint32 index) noexcept { everywhere += index; });
    CHECK((everywhere == 2 && grid.IsEverywhere(2) && TimesFound(grid, Vec3d{}, 2) == 0));
    CHECK(grid.Place(2, Vec3d{}, 10.0));
    CHECK((!grid.IsEverywhere(2) && TimesFound(grid, Vec3d{}, 2) == 1));
    grid.PlaceEverywhere(2);
    CHECK((TimesFound(grid, Vec3d{}, 2) == 0));
    grid.Remove(2);
    grid.Remove(2);
    grid.VisitEverywhere([](uint32) noexcept { CHECK(false); });
}

// 여러 크기의 원을 넣고 옮기고 빼며, 모두 재는 것과 견준다. 할당도 실패시킨다.
TEST(NetInterestGrid_MatchesMeasuringEverything) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NetInterestGrid grid;
    RandomStream random(2'026);
    struct Circle {
        Vec3d center;
        double reach = 0.0;
        bool isIn = false;
        bool isEverywhere = false;
    };

    constexpr uint32 Most = 400;
    Circle circles[Most];
    uint32 covered = 1;
    uint32 failures = 0;
    REQUIRE(grid.TryCover(covered));
    const auto place = [&](double extent) noexcept {
        return Vec3d{(random.NextDouble01() - 0.5) * extent, (random.NextDouble01() - 0.5) * extent,
                     (random.NextDouble01() - 0.5) * extent * 0.1};
    };

    for (uint32 step = 0; step < 4'000; ++step) {
        if (covered < Most && random.NextUInt32Below(8) == 0) {
            const uint32 next = math::Min(covered + 1 + random.NextUInt32Below(4), Most);
            if (random.NextBool()) {
                failing.FailOnAttempt(random.NextUInt32Below(4) == 0 ? 2 : 1);
            }

            const bool isGrown = static_cast<bool>(grid.TryCover(next));
            failing.DisableFailure();
            covered = isGrown ? next : covered;
            failures += isGrown ? 0 : 1;
        }

        if (covered == 1) {
            continue;
        }

        if (random.NextUInt32Below(500) == 0) {
            grid.SetCellSize(1'000.0 + random.NextDouble01() * 100'000.0);
        }

        const uint32 index = 1 + random.NextUInt32Below(covered - 1);
        Circle& circle = circles[index];
        const uint32 pick = random.NextUInt32Below(10);
        if (pick == 0) {
            grid.Remove(index);
            circle = Circle{};
        } else if (pick == 1) {
            grid.PlaceEverywhere(index);
            circle = Circle{};
            circle.isIn = true;
            circle.isEverywhere = true;
        } else {
            constexpr double Sizes[] = {0.0, 30.0, 900.0, 15'000.0, 200'000.0};
            circle = Circle{.center = place(400'000.0),
                            .reach = Sizes[random.NextUInt32Below(5)] * random.NextDouble01(),
                            .isIn = true};
            (void)grid.Place(index, circle.center, circle.reach);
        }

        if (step % 8 != 0) {
            continue;
        }

        const Vec3d view = random.NextBool() ? place(400'000.0) : circle.center;
        uint32 times[Most] = {};
        grid.VisitAround(view, [&](uint32 found) noexcept { ++times[found]; });
        uint32 inLayers = 0;
        for (uint32 layer = 0; layer < NetInterestGrid::LayerCount; ++layer) {
            inLayers += grid.CountIn(layer);
        }

        bool isRight = true;
        uint32 everywhere = grid.EverywhereCount();
        for (uint32 at = 1; at < covered; ++at) {
            const Circle& each = circles[at];
            const bool isPlaced = each.isIn && !each.isEverywhere;
            const double edge = each.reach * Keep;
            isRight =
                isRight && grid.Contains(at) == each.isIn &&
                grid.IsEverywhere(at) == each.isEverywhere && times[at] <= 1 &&
                (isPlaced || times[at] == 0) &&
                (!isPlaced || DistanceSquared(view, each.center) > edge * edge || times[at] == 1);
            inLayers -= isPlaced ? 1 : 0;
            everywhere -= each.isEverywhere ? 1 : 0;
        }

        CHECK((isRight && inLayers == 0 && everywhere == 0));
    }

    CHECK(covered == Most);
    CHECK(failures >= 3);
}

TEST(NetInterestGrid_CellSizeIsClampedAndKeepsEverything) {
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(3));
    (void)grid.Place(1, Vec3d{5'000.0, 0.0, 0.0}, 4'000.0);
    grid.PlaceEverywhere(2);
    for (const double size :
         {1.0, 1.0e12, platform::PlatformMath::QuietNaN<double>(), 7'000.0, 7'000.0}) {
        grid.SetCellSize(size);
        CHECK((TimesFound(grid, Vec3d{9'400.0, 0.0, 0.0}, 1) == 1 && grid.IsEverywhere(2)));
        CHECK(grid.EverywhereCount() == 1);
        CHECK(grid.ReachOf(1) == 4'000.0);
    }
}

} // namespace net_interest_grid_tests_file
} // namespace rocks::net::test
