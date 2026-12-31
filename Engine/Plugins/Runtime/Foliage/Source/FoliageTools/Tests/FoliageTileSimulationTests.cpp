// 타일 하나를 자라게 하는 모의의 시험(Docs/Design/Foliage 13.3절): 씨앗의 수, 겹침의 승부, 그늘,
// 나이와 배율, 난수의 계보, 한도와 취소.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Spawn/FoliageRivalGrid.h"
#include "FoliageSpawnTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Foliage/FoliageHash.h>
#include <Platform/Memory.h>

namespace rocks::test::foliage_tile_simulation_tests_file {

using namespace foliage_spawn;

namespace {

constexpr double SmallTile = 2000.0;

// 넘친 자리까지 서로 살 수 없는 두 식물의 수다.
usize CountFights(const FoliageSpawnPlan& plan, Span<const FoliageSpawnPlant> plants) noexcept {
    usize fights = 0;
    for (usize a = 0; a < plants.Size(); ++a) {
        for (usize b = a + 1; b < plants.Size(); ++b) {
            fights += CannotShare(plan, plants[a], plants[b]) ? 1 : 0;
        }
    }

    return fights;
}

} // namespace

// 겹치지 않는 종류는 뿌린 씨앗이 모두 남는다. 수는 밀도의 제곱 × 넓이이고, 번호는 자리의 차례다.
TEST(FoliageTools_TileSeedCount) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    REQUIRE(AddSpawnType(plan, MakeSpawnType(1, 0.0f)));
    CHECK(plan.types[0].SeedCount(SmallTile) == 64);

    auto tile = SimulateFoliageTile(plan, 0);
    REQUIRE(tile);
    CHECK(tile.Value().plants.Size() == 64);
    usize first = 0;
    // 그늘 반지름도 0이라 씨앗을 옮기지 않는다. 모두 타일 안이다.
    CHECK(tile.Value().Region(IntVec2(0, 0), first).Size() == 64);
    CHECK(first == 0);
    for (const FoliageSpawnPlant& plant : tile.Value().plants) {
        CHECK(plant.place.x >= 0.0 && plant.place.x < SmallTile);
        CHECK(plant.place.y >= 0.0 && plant.place.y < SmallTile);
        CHECK(plant.age == 0.0f);
        CHECK(plant.scale == 1.0f);
    }
}

// 같은 값은 같은 숲이고, 난수나 타일의 종류가 다르면 다른 숲이다.
TEST(FoliageTools_TileIsRepeatable) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    REQUIRE(AddSpawnType(plan, MakeSpreadingType(1, 60.0f)));
    auto first = SimulateFoliageTile(plan, 1);
    auto again = SimulateFoliageTile(plan, 1);
    auto other = SimulateFoliageTile(plan, 2);
    plan.randomSeed = 43;
    auto reseeded = SimulateFoliageTile(plan, 1);
    REQUIRE(first && again && other && reseeded);
    CHECK(!first.Value().plants.IsEmpty());
    CHECK(SamePlants(first.Value().plants.View(), again.Value().plants.View()));
    CHECK(!SamePlants(first.Value().plants.View(), other.Value().plants.View()));
    CHECK(!SamePlants(first.Value().plants.View(), reseeded.Value().plants.View()));
}

// 자라고 퍼진 뒤에도 서로 겹치는 것이 없다. 크기가 아주 다른 종류가 섞여도 그렇다. 자리마다 모여
// 있고 모의하는 곳을 벗어나지 않는다.
TEST(FoliageTools_TileKeepsPlantsApart) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    REQUIRE(AddSpawnType(plan, MakeSpreadingType(1, 200.0f)));
    FoliageSpawnTypeValues bush = MakeSpreadingType(2, 30.0f);
    bush.shadeRadius = 60.0f;
    bush.initialSeedDensity = 4.0f;
    REQUIRE(AddSpawnType(plan, Move(bush)));
    FoliageSpawnTypeValues fern = MakeSpreadingType(3, 5.0f);
    fern.canGrowInShade = true;
    fern.initialSeedDensity = 6.0f;
    REQUIRE(AddSpawnType(plan, Move(fern)));

    auto tile = SimulateFoliageTile(plan, 3);
    REQUIRE(tile);
    const Span<const FoliageSpawnPlant> plants = tile.Value().plants.View();
    for (uint32 type = 0; type < 3; ++type) {
        CHECK(CountOf(plants, type) > 0);
    }

    CHECK(CountFights(plan, plants) == 0);

    usize total = 0;
    for (int32 y = -1; y <= 1; ++y) {
        for (int32 x = -1; x <= 1; ++x) {
            usize first = 0;
            const auto region = tile.Value().Region(IntVec2(x, y), first);
            CHECK(first == total);
            total += region.Size();
            for (const FoliageSpawnPlant& plant : region) {
                CHECK(plant.place.x >= x * SmallTile && plant.place.x < (x + 1) * SmallTile);
                CHECK(plant.place.y >= y * SmallTile && plant.place.y < (y + 1) * SmallTile);
            }
        }
    }

    CHECK(total == plants.Size());
    CHECK(total > tile.Value().regionStart[5] - tile.Value().regionStart[4]);
}

// 한 식물만 남는 타일에서 이기는 차례는 우선순위, 나이다.
TEST(FoliageTools_TileStrongerWins) {
    FoliageSpawnPlan plan = MakeSpawnPlan(1000.0);
    FoliageSpawnTypeValues weak = MakeSpawnType(1, 9000.0f);
    weak.maxInitialAge = 10.0f;
    FoliageSpawnTypeValues strong = MakeSpawnType(2, 9000.0f);
    strong.overlapPriority = 1.0f;
    REQUIRE(AddSpawnType(plan, Move(weak)));
    REQUIRE(AddSpawnType(plan, Move(strong)));
    for (FoliageSpawnTypeValues& type : plan.types) {
        // 그늘만큼 밀려나 자리 밖으로 나가지 않게 한다.
        type.shadeRadius = 0.0f;
    }

    auto tile = SimulateFoliageTile(plan, 0);
    REQUIRE(tile);
    REQUIRE(tile.Value().plants.Size() == 1);
    CHECK(tile.Value().plants[0].type == 1);

    // 우선순위가 같으면 나이가 많은 쪽이다. 두 번째 종류는 모두 0살이다.
    plan.types[1].overlapPriority = 0.0f;
    auto older = SimulateFoliageTile(plan, 0);
    REQUIRE(older);
    REQUIRE(older.Value().plants.Size() == 1);
    CHECK(older.Value().plants[0].type == 0);
    CHECK(older.Value().plants[0].age > 5.0f);

    // 나이도 같으면 배율이 큰 쪽이다.
    plan.types[0].maxInitialAge = 0.0f;
    plan.types[0].proceduralScale = Interval<float>{1.5f, 1.5f};
    auto larger = SimulateFoliageTile(plan, 0);
    REQUIRE(larger);
    REQUIRE(larger.Value().plants.Size() == 1);
    CHECK(larger.Value().plants[0].type == 0);
}

// 그늘만 닿으면 그늘에서 자라는 종류는 지지 않는다. 자라지 못하는 종류는 진다.
TEST(FoliageTools_TileShade) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    FoliageSpawnTypeValues tree = MakeSpawnType(1, 20.0f);
    tree.shadeRadius = 1500.0f;
    tree.overlapPriority = 1.0f;
    tree.initialSeedDensity = 1.0f;
    FoliageSpawnTypeValues fern = MakeSpawnType(2, 5.0f);
    fern.initialSeedDensity = 5.0f;
    // 나무와 다른 자리에서 시작한다.
    fern.distributionSeed = 1;
    REQUIRE(AddSpawnType(plan, Move(tree)));
    REQUIRE(AddSpawnType(plan, Move(fern)));

    auto lit = SimulateFoliageTile(plan, 0);
    REQUIRE(lit);
    plan.types[1].canGrowInShade = true;
    auto shaded = SimulateFoliageTile(plan, 0);
    REQUIRE(shaded);
    CHECK(CountOf(lit.Value().plants.View(), 0) >= 1);
    CHECK(CountOf(lit.Value().plants.View(), 0) == CountOf(shaded.Value().plants.View(), 0));
    CHECK(CountOf(lit.Value().plants.View(), 1) * 2 < CountOf(shaded.Value().plants.View(), 1));
    CHECK(CountFights(plan, shaded.Value().plants.View()) == 0);
}

// 그늘에서 싹트는 종류는 다 자란 나무의 줄기 바로 밖에 난다. 줄기에 부딪혀 없어지지 않는다.
TEST(FoliageTools_TileSpawnsInShade) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    FoliageSpawnTypeValues tree = MakeSpreadingType(1, 150.0f);
    tree.shadeRadius = 400.0f;
    FoliageSpawnTypeValues fern = MakeSpawnType(2, 10.0f);
    fern.canGrowInShade = true;
    fern.spawnsInShade = true;
    fern.initialSeedDensity = 1.0f;
    REQUIRE(AddSpawnType(plan, Move(tree)));
    REQUIRE(AddSpawnType(plan, Move(fern)));

    auto tile = SimulateFoliageTile(plan, 0);
    REQUIRE(tile);
    const Span<const FoliageSpawnPlant> plants = tile.Value().plants.View();
    usize ferns = 0;
    for (const FoliageSpawnPlant& plant : plants) {
        if (plant.type != 1) {
            continue;
        }

        ++ferns;
        double gap = 1.0e9;
        for (const FoliageSpawnPlant& other : plants) {
            if (other.type == 0) {
                const double trunk = 150.0 * static_cast<double>(other.scale);
                gap = math::Min(gap, math::Abs(PlantDistance(plant, other) - trunk - 10.0));
            }
        }

        CHECK(gap < 0.01);
    }

    // 다른 나무의 줄기나 다른 고사리와 부딪힌 것만 없어진다.
    CHECK(ferns >= 2);
    CHECK(CountFights(plan, plants) == 0);

    // 나무가 없으면 보통 씨앗처럼 난다.
    plan.types[0].initialSeedDensity = 0.0f;
    auto alone = SimulateFoliageTile(plan, 0);
    REQUIRE(alone);
    CHECK(CountOf(alone.Value().plants.View(), 1) >= 3);
}

// 나이는 단계마다 1씩 늘고 maxAge를 넘지 않는다. 배율은 커브를 따른다.
TEST(FoliageTools_TileAgesAndScales) {
    FoliageSpawnTypeValues values = MakeSpawnType(1, 10.0f);
    values.proceduralScale = Interval<float>{1.0f, 3.0f};
    CHECK(values.ScaleAt(0.0f) == 1.0f);
    CHECK(values.ScaleAt(5.0f) == 2.0f);
    CHECK(values.ScaleAt(10.0f) == 3.0f);
    CHECK(values.ScaleAt(20.0f) == 3.0f);
    CHECK(values.AgeAfter(2.5f, 3) == 5.5f);
    CHECK(values.AgeAfter(8.5f, 3) == 9.5f);
    CHECK(values.AgeAfter(12.0f, 3) == 12.0f);
    CHECK(values.AgeAfter(2.5f, -3) == 2.5f);
    CHECK(values.LargestReach() == 30.0);

    // 커브의 값은 0–1로 자른다.
    REQUIRE(values.scaleCurve.TryAddKey(0.0f, 1.0f));
    REQUIRE(values.scaleCurve.TryAddKey(1.0f, 4.0f));
    CHECK(values.ScaleAt(0.0f) == 3.0f);
    CHECK(values.ScaleAt(10.0f) == 3.0f);
    values.scaleCurve.Reset();

    values.numSteps = 4;
    values.collisionRadius = 0.0f;
    values.shadeRadius = 0.0f;
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    REQUIRE(AddSpawnType(plan, Move(values)));
    auto tile = SimulateFoliageTile(plan, 0);
    REQUIRE(tile);
    for (const FoliageSpawnPlant& plant : tile.Value().plants) {
        CHECK(plant.age == 4.0f);
        CHECK(math::IsNearlyEqual(plant.scale, 1.8f, 1.0e-5f));
    }

    // maxAge가 0이면 처음부터 다 자란 크기다.
    plan.types[0].maxAge = 0.0f;
    auto ageless = SimulateFoliageTile(plan, 0);
    REQUIRE(ageless);
    REQUIRE(!ageless.Value().plants.IsEmpty());
    CHECK(ageless.Value().plants[0].age == 0.0f);
    CHECK(ageless.Value().plants[0].scale == 3.0f);
}

// 처음 나이가 maxAge보다 많거나, 단계가 maxAge보다 많아도 끝나고 겹치지 않는다.
TEST(FoliageTools_TileOddAges) {
    for (const float maxAge : {0.0f, 1.5f, 5.0f}) {
        FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
        FoliageSpawnTypeValues type = MakeSpreadingType(1, 60.0f);
        type.maxAge = maxAge;
        type.maxInitialAge = 8.0f;
        type.numSteps = 6;
        type.seedsPerStep = 1;
        REQUIRE(AddSpawnType(plan, Move(type)));
        auto tile = SimulateFoliageTile(plan, 0);
        REQUIRE(tile);
        CHECK(!tile.Value().plants.IsEmpty());
        CHECK(CountFights(plan, tile.Value().plants.View()) == 0);
    }
}

// 떨어진 씨앗은 다 자랐을 때 부모와 닿지 않는 거리에 난다. 타일 밖으로도 넘친다.
TEST(FoliageTools_TileSpreads) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    FoliageSpawnTypeValues type = MakeSpreadingType(1, 40.0f);
    type.initialSeedDensity = 0.5f;
    type.maxInitialAge = 0.0f;
    REQUIRE(AddSpawnType(plan, Move(type)));
    REQUIRE(plan.types[0].SeedCount(SmallTile) == 1);
    auto grown = SimulateFoliageTile(plan, 0);
    REQUIRE(grown);
    CHECK(grown.Value().plants.Size() > 4);

    plan.types[0].numSteps = 1;
    plan.types[0].seedsPerStep = 1;
    plan.types[0].spreadVariance = 0.0f;
    auto pair = SimulateFoliageTile(plan, 0);
    REQUIRE(pair);
    REQUIRE(pair.Value().plants.Size() == 2);
    // 부모는 1살이고 씨앗은 0살이다. 남은 네 단계를 자란 배율은 2.0과 1.8이다.
    const double expected = 40.0 * (2.0 + 1.8) + 50.0;
    CHECK(math::Abs(PlantDistance(pair.Value().plants[0], pair.Value().plants[1]) - expected) <
          0.01);
}

// 난수가 식물의 계보에서 나오므로, 지지 않는 식물은 종류를 더해도 bit까지 그대로다.
TEST(FoliageTools_TileLineageIsStable) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    FoliageSpawnTypeValues tree = MakeSpreadingType(1, 60.0f);
    tree.overlapPriority = 1.0f;
    REQUIRE(AddSpawnType(plan, Move(tree)));
    auto before = SimulateFoliageTile(plan, 0);
    FoliageSpawnTypeValues fern = MakeSpreadingType(2, 10.0f);
    fern.canGrowInShade = true;
    REQUIRE(AddSpawnType(plan, Move(fern)));
    auto after = SimulateFoliageTile(plan, 0);
    REQUIRE(before && after);
    CHECK(CountOf(after.Value().plants.View(), 1) > 0);
    CHECK(CountOf(after.Value().plants.View(), 0) == before.Value().plants.Size());

    for (const FoliageSpawnPlant& plant : before.Value().plants) {
        usize same = 0;
        for (const FoliageSpawnPlant& other : after.Value().plants) {
            same += SamePlant(plant, other) ? 1 : 0;
        }

        CHECK(same == 1);
    }

    // distributionSeed가 다르면 그늘이 더 큰 종류를 더해도 자리가 밀리지 않는다.
    plan.types[1].distributionSeed = 3;
    plan.types[1].shadeRadius = 150.0f;
    plan.types[1].overlapPriority = 0.0f;
    auto shaded = SimulateFoliageTile(plan, 0);
    REQUIRE(shaded);
    CHECK(CountOf(shaded.Value().plants.View(), 0) == before.Value().plants.Size());
}

// 뿌린 것의 대부분이 죽는 숲이다. 도는 동안 죽은 것을 비워도 남은 것끼리 겹치지 않고, 그늘에서
// 싹트는 종류도 제 나무 곁에 난다.
TEST(FoliageTools_TileCrowdedForest) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    FoliageSpawnTypeValues tree = MakeSpreadingType(1, 60.0f);
    tree.initialSeedDensity = 150.0f;
    FoliageSpawnTypeValues fern = MakeSpreadingType(2, 20.0f);
    fern.initialSeedDensity = 150.0f;
    fern.canGrowInShade = true;
    fern.spawnsInShade = true;
    REQUIRE(AddSpawnType(plan, Move(tree)));
    REQUIRE(AddSpawnType(plan, Move(fern)));
    REQUIRE(plan.types[0].SeedCount(SmallTile) > 20000);
    auto tile = SimulateFoliageTile(plan, 1);
    auto again = SimulateFoliageTile(plan, 1);
    REQUIRE(tile && again);
    const Array<FoliageSpawnPlant>& plants = tile.Value().plants;
    CHECK(SamePlants(plants.View(), again.Value().plants.View()));
    CHECK(CountOf(plants.View(), 0) > 20);
    CHECK(CountOf(plants.View(), 1) > 20);
    CHECK(CountFights(plan, plants.View()) == 0);
}

// 그늘에서 자라는 둘은 그늘이 닿는 것만으로는 서로를 보지 않는다. 풀밭의 시간이 여기서 갈린다.
TEST(FoliageTools_RivalsAreNeededOnly) {
    FoliageSpawnPlan plan = MakeSpawnPlan(1000.0);
    FoliageSpawnTypeValues grass = MakeSpawnType(1, 5.0f);
    grass.shadeRadius = 200.0f;
    grass.canGrowInShade = true;
    FoliageSpawnTypeValues tree = MakeSpawnType(2, 10.0f);
    tree.shadeRadius = 200.0f;
    REQUIRE(AddSpawnType(plan, Move(grass)));
    REQUIRE(AddSpawnType(plan, Move(tree)));
    FoliageRivalGrid grid(plan);
    FoliageSpawnPlant plant;
    // 25 cm마다 풀 100포기와, 그 가운데의 나무 하나다.
    for (uint32 number = 0; number < 100; ++number) {
        plant.place = Vec2d((number % 10) * 25.0, (number / 10) * 25.0);
        REQUIRE(grid.Add(number, plant));
    }

    plant.type = 1;
    plant.place = Vec2d(110.0, 110.0);
    REQUIRE(grid.Add(100, plant));
    const auto countRivals = [&](uint32 type, bool& sawTree) noexcept {
        FoliageSpawnPlant asking;
        asking.type = type;
        asking.place = Vec2d(112.0, 112.0);
        usize count = 0;
        grid.ForEachRival(asking, [&](uint32 number) noexcept {
            sawTree = sawTree || number == 100;
            ++count;
            return true;
        });
        return count;
    };
    bool sawTree = false;
    CHECK(countRivals(0, sawTree) < 12 && sawTree);
    sawTree = false;
    CHECK(countRivals(1, sawTree) == 101 && sawTree);
    grid.Remove(100);
    sawTree = false;
    CHECK(countRivals(1, sawTree) == 100 && !sawTree);
}

// distributionSeed가 같은 종류는 같은 자리에서 시작한다.
TEST(FoliageTools_TileDistributionSeed) {
    const auto nearest = [](int32 seed, double& out) noexcept {
        FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
        FoliageSpawnTypeValues first = MakeSpawnType(1, 0.0f);
        FoliageSpawnTypeValues second = MakeSpawnType(2, 0.0f);
        first.initialSeedDensity = 1.0f;
        second.initialSeedDensity = 1.0f;
        second.distributionSeed = seed;
        REQUIRE(AddSpawnType(plan, Move(first)));
        REQUIRE(AddSpawnType(plan, Move(second)));
        auto tile = SimulateFoliageTile(plan, 0);
        REQUIRE(tile);
        REQUIRE(tile.Value().plants.Size() == 8);
        out = 0.0;
        for (const FoliageSpawnPlant& a : tile.Value().plants) {
            double least = 1.0e9;
            for (const FoliageSpawnPlant& b : tile.Value().plants) {
                least = a.type != b.type ? math::Min(least, PlantDistance(a, b)) : least;
            }

            out = math::Max(out, least);
        }
    };
    double together = 0.0;
    double apart = 0.0;
    nearest(0, together);
    nearest(5, apart);
    CHECK(together == 0.0);
    CHECK(apart > 50.0);

    // 크기가 있으면 같은 자리를 둘러싸고 난다. 한 점에 몰려 서로를 없애지 않는다.
    FoliageSpawnPlan plan = MakeSpawnPlan(4000.0);
    REQUIRE(AddSpawnType(plan, MakeSpawnType(1, 100.0f)));
    REQUIRE(AddSpawnType(plan, MakeSpawnType(2, 10.0f)));
    plan.types[0].overlapPriority = 1.0f;
    for (FoliageSpawnTypeValues& type : plan.types) {
        type.initialSeedDensity = 2.0f;
    }

    auto tile = SimulateFoliageTile(plan, 0);
    REQUIRE(tile);
    CHECK(CountOf(tile.Value().plants.View(), 0) > 16);
    CHECK(CountOf(tile.Value().plants.View(), 1) > 16);
}

// 한도를 넘으면 가장 많은 종류를 알려 준다. 취소하면 멈춘다.
TEST(FoliageTools_TileLimits) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    FoliageSpawnTypeValues few = MakeSpawnType(1, 0.0f);
    few.initialSeedDensity = 1.0f;
    REQUIRE(AddSpawnType(plan, Move(few)));
    REQUIRE(AddSpawnType(plan, MakeSpawnType(2, 0.0f)));

    uint32 crowded = 9;
    FoliageSpawnLimits plants;
    plants.plants = 30;
    CHECK(SimulateFoliageTile(plan, 0, {}, plants, &crowded).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(crowded == 1);

    crowded = 9;
    FoliageSpawnLimits seeds;
    seeds.seeds = 60;
    CHECK(SimulateFoliageTile(plan, 0, {}, seeds, &crowded).Error() == ErrorCode::CapacityExceeded);
    CHECK(crowded == 1);

    // 씨앗이 많아 멈췄으면 자란 식물이 아니라 씨앗이 많은 종류를 알린다.
    plan.types[0].initialSeedDensity = 3.0f;
    plan.types[1].canGrowInShade = true;
    plan.types[1].spawnsInShade = true;
    crowded = 9;
    CHECK(SimulateFoliageTile(plan, 0, {}, seeds, &crowded).Error() == ErrorCode::CapacityExceeded);
    CHECK(crowded == 1);

    SystemAllocator allocator;
    auto source = CancelSource::Create(allocator);
    REQUIRE(source);
    source.Value().Cancel();
    CHECK(SimulateFoliageTile(plan, 0, source.Value().Token()).Error() == ErrorCode::Cancelled);
}

// 종류가 없으면 빈 타일이다.
TEST(FoliageTools_TileWithoutTypes) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    auto tile = SimulateFoliageTile(plan, 0);
    REQUIRE(tile);
    CHECK(tile.Value().plants.IsEmpty());
    CHECK(plan.LargestReach() == 0.0);
}

// 저장한 숲의 모양이 플랫폼이나 컴파일러에 따라 달라지지 않는다. 값이 바뀌면 이미 만든 숲도 다시
// 뿌릴 때 바뀐다. 일부러 규칙을 고쳤을 때만 이 수를 고친다.
TEST(FoliageTools_TileGolden) {
    FoliageSpawnPlan plan = MakeSpawnPlan(SmallTile);
    REQUIRE(AddSpawnType(plan, MakeSpreadingType(1, 60.0f)));
    FoliageSpawnTypeValues fern = MakeSpreadingType(2, 10.0f);
    fern.canGrowInShade = true;
    fern.spawnsInShade = true;
    REQUIRE(fern.scaleCurve.TryAddKey(0.0f, 0.0f));
    REQUIRE(fern.scaleCurve.TryAddKey(1.0f, 1.0f));
    REQUIRE(AddSpawnType(plan, Move(fern)));
    auto tile = SimulateFoliageTile(plan, 0);
    REQUIRE(tile);

    uint64 hash = tile.Value().plants.Size();
    for (const FoliageSpawnPlant& plant : tile.Value().plants) {
        hash = AddFoliageHash(hash, plant.key);
        hash = AddFoliageHash(hash, platform::BitCast<uint64>(plant.place.x));
        hash = AddFoliageHash(hash, platform::BitCast<uint64>(plant.place.y));
        hash = AddFoliageHash(hash, platform::BitCast<uint32>(plant.age));
        hash = AddFoliageHash(hash, platform::BitCast<uint32>(plant.scale));
    }

    CHECK(hash == 0xe75938940640d59dull);
}

} // namespace rocks::test::foliage_tile_simulation_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
