// 타일을 이어 붙이기의 시험(Docs/Design/Foliage 13.4절): 이음매의 겹침과 밀도, 나란한 볼륨, 음수
// 좌표, 한도와 취소.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <FoliageTools/Spawn/FoliageTileJoin.h>

namespace rocks::test::foliage_tile_join_tests_file {

using namespace foliage_spawn;

namespace {

constexpr double JoinTile = 2000.0;

Box2<double> AreaOf(double minX, double minY, double maxX, double maxY) noexcept {
    return Box2<double>(Vec2d(minX, minY), Vec2d(maxX, maxY));
}

bool SameSpot(const FoliageSpawnSpot& a, const FoliageSpawnSpot& b) noexcept {
    return a.tile == b.tile && a.number == b.number && SamePlant(a.plant, b.plant);
}

usize CountSame(Span<const FoliageSpawnSpot> spots, const FoliageSpawnSpot& wanted) noexcept {
    usize count = 0;
    for (const FoliageSpawnSpot& spot : spots) {
        count += SameSpot(spot, wanted) ? 1 : 0;
    }

    return count;
}

bool HasVariant(const Array<uint32>& variants, uint32 wanted) noexcept {
    for (const uint32 variant : variants) {
        if (variant == wanted) {
            return true;
        }
    }

    return false;
}

// 나무와 그늘에서 싹트는 고사리다. 둘 다 타일 밖으로 넘친다.
bool AddForest(FoliageSpawnPlan& plan) noexcept {
    FoliageSpawnTypeValues tree = MakeSpreadingType(1, 100.0f);
    tree.shadeRadius = 160.0f;
    FoliageSpawnTypeValues fern = MakeSpreadingType(2, 30.0f);
    fern.canGrowInShade = true;
    fern.spawnsInShade = true;
    return AddSpawnType(plan, Move(tree)) && AddSpawnType(plan, Move(fern));
}

} // namespace

// 타일의 경계에서도 겹치는 식물이 없고, 같은 식물이 두 번 나오지 않는다. 원점의 양쪽이 같다.
TEST(FoliageTools_JoinHasNoOverlaps) {
    FoliageSpawnPlan plan = MakeSpawnPlan(JoinTile);
    REQUIRE(AddForest(plan));
    FoliageTileCache tiles(plan);
    const auto area = AreaOf(-3000.0, -3000.0, 3000.0, 3000.0);
    auto joined = JoinFoliageTiles(tiles, area);
    REQUIRE(joined);
    const Span<const FoliageSpawnSpot> spots = joined.Value().View();
    REQUIRE(spots.Size() > 50);

    usize fights = 0;
    usize spilled = 0;
    for (usize a = 0; a < spots.Size(); ++a) {
        const FoliageSpawnSpot& spot = spots[a];
        CHECK(spot.plant.place.x >= -3000.0 && spot.plant.place.x < 3000.0);
        CHECK(spot.plant.place.y >= -3000.0 && spot.plant.place.y < 3000.0);
        spilled += static_cast<int32>(math::Floor(spot.plant.place.x / JoinTile)) != spot.tile.x;
        for (usize b = a + 1; b < spots.Size(); ++b) {
            fights += CannotShare(plan, spot.plant, spots[b].plant) ? 1 : 0;
        }

        if (a > 0) {
            const FoliageSpawnSpot& before = spots[a - 1];
            const bool ordered = before.tile.y != spot.tile.y   ? before.tile.y < spot.tile.y
                                 : before.tile.x != spot.tile.x ? before.tile.x < spot.tile.x
                                                                : before.number < spot.number;
            CHECK(ordered);
        }
    }

    CHECK(fights == 0);
    CHECK(spilled > 0);
}

// 나란한 두 볼륨의 숲을 합치면 큰 볼륨 하나의 숲이다. 경계는 타일의 경계와 어긋난다.
TEST(FoliageTools_JoinSplitsCleanly) {
    FoliageSpawnPlan plan = MakeSpawnPlan(JoinTile);
    REQUIRE(AddForest(plan));
    FoliageTileCache all(plan);
    FoliageTileCache left(plan);
    FoliageTileCache right(plan);
    auto whole = JoinFoliageTiles(all, AreaOf(-2500.0, -700.0, 3500.0, 2600.0));
    auto first = JoinFoliageTiles(left, AreaOf(-2500.0, -700.0, 777.0, 2600.0));
    auto second = JoinFoliageTiles(right, AreaOf(777.0, -700.0, 3500.0, 2600.0));
    REQUIRE(whole && first && second);
    CHECK(whole.Value().Size() == first.Value().Size() + second.Value().Size());
    for (const FoliageSpawnSpot& spot : whole.Value()) {
        const auto& part = spot.plant.place.x < 777.0 ? first.Value() : second.Value();
        CHECK(CountSame(part.View(), spot) == 1);
    }
}

// 이음매 둘레의 밀도가 안쪽과 비슷하다. 넘친 식물을 버리면 여기가 성겨진다.
TEST(FoliageTools_JoinSeamDensity) {
    FoliageSpawnPlan plan = MakeSpawnPlan(4000.0, 16);
    FoliageSpawnTypeValues type = MakeSpreadingType(1, 60.0f);
    REQUIRE(AddSpawnType(plan, Move(type)));
    FoliageTileCache tiles(plan);
    auto joined = JoinFoliageTiles(tiles, AreaOf(0.0, 0.0, 32000.0, 32000.0));
    REQUIRE(joined);
    // 이음매에서 4 m 안과 그보다 안쪽이다.
    constexpr double Band = 400.0;
    usize seam = 0;
    for (const FoliageSpawnSpot& spot : joined.Value()) {
        const auto depth = [](double value) noexcept {
            const double inside = value - math::Floor(value / 4000.0) * 4000.0;
            return math::Min(inside, 4000.0 - inside);
        };
        seam += depth(spot.plant.place.x) < Band || depth(spot.plant.place.y) < Band ? 1 : 0;
    }

    const double innerShare = (3200.0 * 3200.0) / (4000.0 * 4000.0);
    const double inner = static_cast<double>(joined.Value().Size() - seam) / innerShare;
    const double outer = static_cast<double>(seam) / (1.0 - innerShare);
    CHECK(joined.Value().Size() > 1000);
    CHECK(outer > inner * 0.9);
    CHECK(outer < inner * 1.15);
}

// 값이 모두 같은 식물이 타일을 덮으면 이긴 쪽을 묻는 사슬이 생긴다. 한쪽으로 끝없이 이어지지
// 않는다.
TEST(FoliageTools_JoinChainsEnd) {
    FoliageSpawnPlan plan = MakeSpawnPlan(JoinTile, 10);
    FoliageSpawnTypeValues type = MakeSpawnType(1, 800.0f);
    type.initialSeedDensity = 2.0f;
    REQUIRE(AddSpawnType(plan, Move(type)));
    FoliageTileCache tiles(plan);
    auto joined = JoinFoliageTiles(tiles, AreaOf(0.0, 0.0, 5000.0, 5000.0));
    REQUIRE(joined);
    REQUIRE(joined.Value().Size() > 2);
    for (usize a = 0; a < joined.Value().Size(); ++a) {
        for (usize b = a + 1; b < joined.Value().Size(); ++b) {
            CHECK(!CannotShare(plan, joined.Value()[a].plant, joined.Value()[b].plant));
        }
    }
}

// 미리 만들어 넣은 타일을 쓰면 그 자리에서 만든 것과 같다. 쓸 종류를 모두 알려 준다.
TEST(FoliageTools_JoinUsesPreparedTiles) {
    FoliageSpawnPlan plan = MakeSpawnPlan(JoinTile, 8);
    REQUIRE(AddForest(plan));
    const auto area = AreaOf(100.0, 100.0, 1900.0, 1900.0);
    Array<uint32> variants(FoliageAllocator());
    REQUIRE(AppendFoliageVariants(plan, area, variants));
    REQUIRE(!variants.IsEmpty());
    FoliageTileCache prepared(plan);
    for (usize index = 0; index < variants.Size(); ++index) {
        CHECK(index == 0 || variants[index - 1] < variants[index]);
        auto tile = SimulateFoliageTile(plan, variants[index]);
        REQUIRE(tile);
        REQUIRE(prepared.Insert(variants[index], Move(tile.Value())));
    }

    FoliageTileCache lazy(plan);
    auto first = JoinFoliageTiles(prepared, area);
    auto second = JoinFoliageTiles(lazy, area);
    REQUIRE(first && second);
    REQUIRE(first.Value().Size() == second.Value().Size());
    for (usize index = 0; index < first.Value().Size(); ++index) {
        CHECK(SameSpot(first.Value()[index], second.Value()[index]));
    }

    for (uint32 variant = 0; variant < plan.uniqueTiles; ++variant) {
        // prepared는 이어 붙이다가 모자란 것을 스스로 만든다. 알려 준 목록과 견준다.
        CHECK(lazy.Find(variant) == nullptr || HasVariant(variants, variant));
    }
}

// 타일의 종류가 고르게 나오고, 숲의 난수가 다르면 놓인 무늬도 다르다.
TEST(FoliageTools_JoinVariantsAreEven) {
    FoliageSpawnPlan plan = MakeSpawnPlan(JoinTile, 10);
    FoliageSpawnPlan other = MakeSpawnPlan(JoinTile, 10);
    other.randomSeed = 7;
    usize counts[10] = {};
    usize same = 0;
    for (int32 y = -50; y < 50; ++y) {
        for (int32 x = -50; x < 50; ++x) {
            const uint32 variant = plan.VariantOf(IntVec2(x, y));
            REQUIRE(variant < 10);
            ++counts[variant];
            same += variant == other.VariantOf(IntVec2(x, y)) ? 1 : 0;
        }
    }

    for (const usize count : counts) {
        CHECK(count > 850 && count < 1150);
    }

    CHECK(same < 1300);
}

// 같은 종류를 두 번 더하지 못한다. 쓸 수 없는 상자, 너무 많은 타일, 너무 많은 식물, 취소.
TEST(FoliageTools_JoinRefusals) {
    FoliageSpawnPlan plan = MakeSpawnPlan(JoinTile);
    FoliageSpawnTypeValues few = MakeSpawnType(1, 0.0f);
    few.initialSeedDensity = 1.0f;
    REQUIRE(AddSpawnType(plan, Move(few)));
    REQUIRE(AddSpawnType(plan, MakeSpawnType(2, 0.0f)));
    CHECK(plan.AddType(MakeSpawnType(1, 5.0f)).Error() == ErrorCode::AlreadyExists);
    CHECK(plan.types.Size() == 2);

    FoliageTileCache tiles(plan);
    CHECK(JoinFoliageTiles(tiles, AreaOf(1.0, 0.0, 0.0, 1.0)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(JoinFoliageTiles(tiles, AreaOf(0.0, 0.0, 1.0e9, 1.0e9)).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(JoinFoliageTiles(tiles, AreaOf(1.0e14, 0.0, 1.1e14, 1.0)).Error() == ErrorCode::Overflow);
    CHECK(tiles.Find(0) == nullptr);
    Array<uint32> variants(FoliageAllocator());
    CHECK(AppendFoliageVariants(plan, AreaOf(0.0, 0.0, 1.0e9, 1.0e9), variants).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(variants.IsEmpty());
    // 한도에 딱 맞춘 상자를 둘이 똑같이 거절한다. 가장자리에 닿는 타일도 센다.
    const auto aligned = AreaOf(0.0, 0.0, 255.0 * JoinTile, 255.0 * JoinTile);
    CHECK(AppendFoliageVariants(plan, aligned, variants).Error() == ErrorCode::CapacityExceeded);
    CHECK(JoinFoliageTiles(tiles, aligned).Error() == ErrorCode::CapacityExceeded);

    FoliageTileCache small(plan, {}, 100);
    REQUIRE(small.Require(0, {}));
    CHECK(small.Require(1, {}).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(small.CrowdedType());
    CHECK(*small.CrowdedType() == 1);
    // 볼륨이 너무 큰 것은 어느 종류의 탓도 아니다.
    CHECK(JoinFoliageTiles(small, AreaOf(0.0, 0.0, 1.0e9, 1.0e9)).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(!small.CrowdedType());
    CHECK(small.Find(0) != nullptr);
    CHECK(small.Find(1) == nullptr);
    CHECK(small.Insert(4, FoliageSimulatedTile()).Error() == ErrorCode::InvalidArgument);

    SystemAllocator allocator;
    auto source = CancelSource::Create(allocator);
    REQUIRE(source);
    source.Value().Cancel();
    CHECK(JoinFoliageTiles(tiles, AreaOf(0.0, 0.0, 100.0, 100.0), source.Value().Token()).Error() ==
          ErrorCode::Cancelled);

    auto empty = JoinFoliageTiles(tiles, AreaOf(5.0, 5.0, 5.0, 5.0));
    REQUIRE(empty);
    CHECK(empty.Value().IsEmpty());
}

} // namespace rocks::test::foliage_tile_join_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
