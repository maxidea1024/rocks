// 숲을 퍼뜨릴 값의 사본의 시험(Docs/Design/Foliage 13.2절): 에셋의 기본값, 사본의 값, 쓸 수 없는
// 값.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Foliage/FoliageSpawner.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

namespace rocks::test::foliage_spawn_type_values_tests_file {

using namespace foliage_spawn;

namespace {

// 등록하지 않은 타입 객체다. 커브가 에셋을 가리키지 않아 Registry에서 읽는 것이 없다.
struct SpawnValueRig {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ObjectRegistry objects{allocator, types, {0x464c3541ull, 1}};
    FoliageTypeStaticMesh type{allocator};

    Result<FoliageSpawnTypeValues> Capture() noexcept {
        AssetId asset;
        asset.value.low = 7;
        return FoliageSpawnTypeValues::Capture(objects, objects.OwnerAccess(), asset, type);
    }
};

} // namespace

// 기본값은 UE의 것이고, 그대로 뿌릴 수 있다.
TEST(FoliageTools_SpawnValuesDefaults) {
    SpawnValueRig rig;
    auto values = rig.Capture();
    REQUIRE(values);
    CHECK(values.Value().asset.value.low == 7);
    CHECK(values.Value().collisionRadius == 100.0f);
    CHECK(values.Value().shadeRadius == 100.0f);
    CHECK(values.Value().numSteps == 3);
    CHECK(values.Value().seedsPerStep == 3);
    CHECK(values.Value().maxAge == 10.0f);
    CHECK(values.Value().ScaleAt(0.0f) == 1.0f);
    CHECK(math::IsNearlyEqual(values.Value().ScaleAt(5.0f), 2.0f, 1.0e-4f));
    CHECK(values.Value().ScaleAt(10.0f) == 3.0f);
    CHECK(values.Value().SeedCount(10000.0) == 100);

    FoliageSpawner spawner(rig.allocator);
    auto plan = FoliageSpawnPlan::Make(spawner);
    REQUIRE(plan);
    CHECK(plan.Value().randomSeed == 42);
    CHECK(plan.Value().tileSize == 10000.0);
    CHECK(plan.Value().uniqueTiles == 10);
    REQUIRE(plan.Value().AddType(Move(values.Value())));
    auto tile = SimulateFoliageTile(plan.Value(), 0);
    REQUIRE(tile);
    CHECK(tile.Value().plants.Size() > 100);
}

// 사본은 그 뒤에 고친 에셋을 따라가지 않는다.
TEST(FoliageTools_SpawnValuesAreCopies) {
    SpawnValueRig rig;
    rig.type.overlapPriority = 2.0f;
    rig.type.canGrowInShade = true;
    auto values = rig.Capture();
    REQUIRE(values);
    rig.type.overlapPriority = 5.0f;
    rig.type.scaleCurve.curve.Reset();
    CHECK(values.Value().overlapPriority == 2.0f);
    CHECK(values.Value().canGrowInShade);
    CHECK(!values.Value().StartsInShade());
    CHECK(values.Value().scaleCurve.KeyCount() == 2);
}

// 범위 밖의 값과 NaN은 거절한다.
TEST(FoliageTools_SpawnValuesRefuseBadValues) {
    constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
    const auto refused = [](auto&& change) noexcept {
        SpawnValueRig rig;
        change(rig.type);
        return rig.Capture().Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refused([](FoliageType& type) noexcept { type.collisionRadius = -1.0f; }));
    CHECK(refused([](FoliageType& type) noexcept { type.shadeRadius = 10001.0f; }));
    CHECK(refused([](FoliageType& type) noexcept { type.numSteps = 101; }));
    CHECK(refused([](FoliageType& type) noexcept { type.seedsPerStep = -1; }));
    CHECK(refused([](FoliageType& type) noexcept { type.initialSeedDensity = NotANumber; }));
    CHECK(refused([](FoliageType& type) noexcept { type.maxAge = -1.0f; }));
    CHECK(refused([](FoliageType& type) noexcept { type.overlapPriority = NotANumber; }));
    CHECK(refused(
        [](FoliageType& type) noexcept { type.proceduralScale = Interval<float>{3.0f, 1.0f}; }));
    CHECK(refused(
        [](FoliageType& type) noexcept { type.proceduralScale = Interval<float>{1.0f, 101.0f}; }));

    SystemAllocator allocator;
    FoliageSpawner spawner(allocator);
    spawner.tileSize = 999.0f;
    CHECK(FoliageSpawnPlan::Make(spawner).Error() == ErrorCode::InvalidArgument);
    spawner.tileSize = NotANumber;
    CHECK(FoliageSpawnPlan::Make(spawner).Error() == ErrorCode::InvalidArgument);
    spawner.tileSize = 1000.0f;
    spawner.numUniqueTiles = 0;
    CHECK(FoliageSpawnPlan::Make(spawner).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::foliage_spawn_type_values_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
