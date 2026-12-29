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
    (void)grid.VisitAround(view,
                           [&](uint32 found, bool) noexcept { times += found == index ? 1 : 0; });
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
    uint32 insides = 0;
    uint32 dropped = 0;
    REQUIRE(grid.TryCover(covered));
    const auto scatter = [&](double extent) noexcept {
        return Vec3d{(random.NextDouble01() - 0.5) * extent, (random.NextDouble01() - 0.5) * extent,
                     (random.NextDouble01() - 0.5) * extent * 0.1};
    };

    for (uint32 step = 0; step < 8'000; ++step) {
        if (covered < Most && random.NextUInt32Below(8) == 0) {
            const uint32 next = math::Min(covered + 1 + random.NextUInt32Below(4), Most);
            if (random.NextBool()) {
                failing.FailOnAttempt(1 + random.NextUInt32Below(3));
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

        // 좁은 데 몰리면 한 칸에 여럿이 들어 묶음이 생기고, 다시 흩어지면 풀린다.
        const bool isCrowded = step / 1'000 % 2 == 1;
        const auto place = [&]() noexcept {
            return isCrowded ? Vec3d{40'000.0, 40'000.0, 0.0} + scatter(20'000.0)
                             : scatter(400'000.0);
        };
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
            constexpr double Sizes[] = {15'000.0, 200'000.0, 0.0, 30.0, 900.0};
            const uint32 sizes = isCrowded ? 2 : 5;
            circle = Circle{.center = place(),
                            .reach = Sizes[random.NextUInt32Below(sizes)] * random.NextDouble01(),
                            .isIn = true};
            (void)grid.Place(index, circle.center, circle.reach);
        }

        if (step % 8 != 0) {
            continue;
        }

        const Vec3d view = random.NextBool() ? place() : circle.center;
        uint32 times[Most] = {};
        bool isInside[Most] = {};
        const uint32 seen = grid.VisitAround(view, [&](uint32 found, bool inside) noexcept {
            ++times[found];
            isInside[found] = inside;
        });
        uint32 given = 0;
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
                (!isPlaced || DistanceSquared(view, each.center) > edge * edge || times[at] == 1) &&
                (!isInside[at] || DistanceSquared(view, each.center) <= each.reach * each.reach);
            given += times[at];
            insides += isInside[at] ? 1 : 0;
            inLayers -= isPlaced ? 1 : 0;
            everywhere -= each.isEverywhere ? 1 : 0;
        }

        CHECK((isRight && inLayers == 0 && everywhere == 0 && given <= seen));
        dropped += seen - given;
    }

    CHECK(covered == Most);
    CHECK(failures >= 3);
    CHECK((insides > 1'000 && dropped > 1'000));
}

// 한 칸의 것은 열여섯씩 묶인다. 들고 나고 옮기는 차례가 어떻든 하나씩 한 번 찾는다.
TEST(NetInterestGrid_CrowdedCellsStayWhole) {
    constexpr uint32 Count = 100;
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(Count + 1));
    RandomStream random(7);
    bool isIn[Count + 1] = {};
    const auto isWhole = [&](const Vec3d& view) noexcept {
        uint32 times[Count + 1] = {};
        const uint32 seen =
            grid.VisitAround(view, [&](uint32 found, bool) noexcept { ++times[found]; });
        uint32 in = 0;
        for (uint32 index = 1; index <= Count; ++index) {
            in += isIn[index] ? 1 : 0;
            if (times[index] != (isIn[index] ? 1 : 0)) {
                return false;
            }
        }

        return seen == in;
    };

    // 열다섯과 열여섯을 여러 번 오간다.
    const Vec3d home{100.0, 100.0, 0.0};
    for (uint32 round = 0; round < 3; ++round) {
        for (uint32 index = 1; index <= 17; ++index) {
            CHECK(grid.Place(index, home, 1'000.0));
            isIn[index] = true;
            CHECK(isWhole(home));
        }

        for (uint32 index = 1; index <= 17; ++index) {
            grid.Remove(round == 1 ? 18 - index : index);
            isIn[round == 1 ? 18 - index : index] = false;
            CHECK(isWhole(home));
        }
    }

    for (uint32 step = 0; step < 3'000; ++step) {
        const uint32 index = 1 + random.NextUInt32Below(Count);
        isIn[index] = random.NextUInt32Below(4) != 0;
        if (isIn[index]) {
            // 이웃한 칸 둘을 오간다. 시점은 그 사이라 언제나 둘 다 본다.
            (void)grid.Place(index, Vec3d{random.NextDouble01() * 200.0 - 100.0, 0.0, 0.0},
                             1'000.0);
        } else {
            grid.Remove(index);
        }

        CHECK(isWhole(Vec3d{}));
        if (step % 1'000 == 999) {
            grid.SetCellSize(5'000.0 + step);
            CHECK(isWhole(Vec3d{}));
        }
    }
}

// 묶음에 적힌 자리와 반경은 옮기거나 반경을 바꾼 만큼 따라간다.
TEST(NetInterestGrid_BlocksFollowTheirMembers) {
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(17));
    for (uint32 index = 1; index <= 16; ++index) {
        (void)grid.Place(index, Vec3d{100.0, 100.0, 0.0}, 10'000.0);
    }

    const Vec3d view{100.0, 100.0, 0.0};
    const auto isInside = [&](uint32 index) noexcept {
        uint32 state = 0; // 없음, 재야 함, 안
        (void)grid.VisitAround(view, [&](uint32 found, bool inside) noexcept {
            state = found == index ? (inside ? 2u : 1u) : state;
        });
        return state;
    };
    CHECK(isInside(3) == 2);
    CHECK(!grid.Place(3, Vec3d{11'600.0, 100.0, 0.0}, 10'000.0)); // 1.1배보다 멀다
    CHECK((isInside(3) == 0 && isInside(4) == 2));
    CHECK(!grid.Place(3, Vec3d{10'600.0, 100.0, 0.0}, 10'000.0)); // 1배와 1.1배 사이
    CHECK(isInside(3) == 1);
    CHECK(!grid.Place(3, Vec3d{10'600.0, 100.0, 0.0}, 11'300.0)); // 반경만 바뀐다
    CHECK(isInside(3) == 2);
    CHECK(!grid.Place(3, Vec3d{100.0, 100.0, 12'000.0}, 10'000.0)); // 높이만 바뀐다
    CHECK(isInside(3) == 0);
    CHECK(!grid.Place(3, Vec3d{100.0, 100.0, 1.0e9}, 10'000.0)); // 줄여 적을 수 없다
    CHECK(isInside(3) == 1);
    CHECK(!grid.Place(3, view, 10'000.0));
    CHECK(isInside(3) == 2);
}

// 줄인 자리의 어긋남이 가장 나쁘게 겹치는 두 곳이다. 단위로 떨어진 자리가 실제보다 축마다 1에
// 가깝게 더 멀어 보이지만, 반경의 1.1배보다 가깝다.
TEST(NetInterestGrid_TheTightestPlacesAreKept) {
    struct Case {
        double reach;
        Vec3d apart; // 단위의 수
    };
    // 앞의 것은 반경을 올리지 않으면, 뒤의 것은 축마다 1을 빼지 않으면 버린다.
    constexpr Case Cases[] = {{10.98, Vec3d(12.001, 1.001, 0.0)},
                              {9.999, Vec3d(6.001, 6.001, 6.001)}};
    constexpr double Unit = NetInterestGrid::MaxCellSize / 1'024.0 / 256.0; // 가장 낮은 층
    for (const Case& each : Cases) {
        NetInterestGrid grid;
        REQUIRE(grid.TryCover(17));
        grid.SetCellSize(NetInterestGrid::MaxCellSize);
        const Vec3d center = Vec3d(20.9995, 20.9995, 20.9995) * Unit;
        for (uint32 index = 1; index <= 16; ++index) {
            (void)grid.Place(index, center, each.reach * Unit);
        }

        const Vec3d view = center + each.apart * Unit;
        const double edge = each.reach * Unit * Keep;
        CHECK((grid.CountIn(0) == 16 && DistanceSquared(view, center) <= edge * edge));
        CHECK((TimesFound(grid, view, 1) == 1 && TimesFound(grid, view, 16) == 1));
    }
}

// 한 칸 번호를 여러 층이 함께 쓰고 bucket도 같을 수 있다. 다른 층의 것과 한 묶음이 되지 않고, 다른
// 층의 묶음을 자기 것으로 읽지 않는다.
TEST(NetInterestGrid_LayersOfTheSameCellStayApart) {
    constexpr uint32 Layers = 6;
    constexpr uint32 Each = 40;
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(Layers * Each + 1));
    for (int32 number = 0; number < 200; ++number) {
        // 층마다 한 변이 두 배이므로 같은 칸 번호의 자리도 두 배씩 멀다.
        for (uint32 layer = 0; layer < Layers; ++layer) {
            const double side = 1'250.0 * static_cast<double>(1u << layer);
            const Vec3d center{(number + 0.5) * side, (number % 7 + 0.5) * side, 0.0};
            for (uint32 at = 0; at < Each; ++at) {
                (void)grid.Place(1 + layer * Each + at, center, side * 0.6);
            }
        }

        for (uint32 layer = 0; layer < Layers; ++layer) {
            CHECK(grid.CountIn(grid.LayerOf(1 + layer * Each)) == Each);
            const Vec3d view = grid.CenterOf(1 + layer * Each);
            bool isWhole = true;
            uint32 times[Layers * Each + 1] = {};
            (void)grid.VisitAround(view, [&](uint32 found, bool isInside) noexcept {
                const double reach = grid.ReachOf(found);
                ++times[found];
                isWhole = isWhole && (!isInside ||
                                      DistanceSquared(view, grid.CenterOf(found)) <= reach * reach);
            });
            for (uint32 index = 1; index <= Layers * Each; ++index) {
                const uint32 least = (index - 1) / Each == layer ? 1 : 0;
                isWhole = isWhole && times[index] >= least && times[index] <= 1;
            }

            CHECK(isWhole);
        }
    }
}

// 아주 높이 있는 시점에서도 안이라고 하지 않는다. 자리의 차이를 자르지 않고 제곱하면 넘친다.
TEST(NetInterestGrid_FarHeightsAreNeverInside) {
    NetInterestGrid grid;
    REQUIRE(grid.TryCover(17));
    for (uint32 index = 1; index <= 16; ++index) {
        (void)grid.Place(index, Vec3d{100.0, 100.0, 0.0}, 15'000.0);
    }

    for (double height = 20'000.0; height < 1.0e8; height *= 1.07) {
        for (const double sign : {1.0, -1.0}) {
            (void)grid.VisitAround(Vec3d{100.0, 100.0, height * sign},
                                   [](uint32, bool) noexcept { CHECK(false); });
        }
    }
}

// 원의 둘레 바로 안팎에서 줄인 값이 거리와 어긋나지 않는다. 칸의 크기와 자리를 넓게 바꾼다.
TEST(NetInterestGrid_ReducedPlacesNeverDisagree) {
    RandomStream random(170);
    const double Reaches[] = {0.0, 0.01, 0.3, 17.0, 900.0, 15'000.0, 18'181.0, 3.0e6, 1.0e10};
    const double Origins[] = {0.0, 1.0, -20'000.0, 1.0e7, -1.0e9, 3.0e13, -1.0e15};
    uint32 insides = 0;
    uint32 dropped = 0;
    for (uint32 round = 0; round < 3'000; ++round) {
        NetInterestGrid grid;
        REQUIRE(grid.TryCover(17));
        const double reach = Reaches[random.NextUInt32Below(9)] * (0.5 + random.NextDouble01() / 2);
        const Vec3d origin{Origins[random.NextUInt32Below(7)], Origins[random.NextUInt32Below(7)],
                           Origins[random.NextUInt32Below(5)]};
        const auto offset = [&](double length) noexcept {
            const Vec3d way{random.NextDouble01() - 0.5, random.NextDouble01() - 0.5,
                            random.NextDouble01() - 0.5};
            return way * (length / math::Max(math::Sqrt(way.LengthSquared()), 1.0e-9));
        };
        Vec3d centers[17];
        for (uint32 index = 1; index <= 16; ++index) {
            centers[index] = origin + offset(reach * 0.01 * random.NextDouble01());
            (void)grid.Place(index, centers[index], reach);
        }

        constexpr double Rings[] = {0.0, 0.97, 0.999, 1.0, 1.02, 1.099, 1.1, 1.101, 1.12, 1.4};
        for (const double ring : Rings) {
            const Vec3d view = centers[1] + offset(reach * ring);
            uint32 state[17] = {};
            const uint32 seen = grid.VisitAround(
                view, [&](uint32 found, bool inside) noexcept { state[found] = inside ? 2 : 1; });
            uint32 given = 0;
            for (uint32 index = 1; index <= 16; ++index) {
                const double distance = DistanceSquared(view, centers[index]);
                const double edge = reach * Keep;
                CHECK((state[index] != 0 || distance > edge * edge));
                CHECK((state[index] != 2 || distance <= reach * reach));
                insides += state[index] == 2 ? 1 : 0;
                given += state[index] != 0 ? 1 : 0;
            }

            dropped += seen - given;
        }
    }

    CHECK((insides > 1'000 && dropped > 1'000));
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
