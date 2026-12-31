// 배율과 한도와 나무 없애기의 시험(Docs/Design/Foliage 8.5절, 8.7절): 충돌이 있는 묶음이 먼저
// 생기고, 밀도를 바꾸거나 하나를 없애도 나머지가 그대로인지.
#include "FoliageDisplayTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Foliage/Cells/FoliageVariation.h>

namespace rocks::test::foliage_density_tests_file {

namespace {

using namespace rocks::test::foliage_display;

constexpr usize PlantCount = 400;

void FillScaledGrass(FoliageTypeStaticMesh& type) noexcept {
    type.startCullDistance = 1000;
    type.endCullDistance = 3001;
    type.enableDensityScaling = true;
    type.enableCullDistanceScaling = true;
    type.enableDiscardOnLoad = true;
}

void FillScaledTree(FoliageTypeStaticMesh& type) noexcept {
    FillScaledGrass(type);
    CHECK(type.collisionProfileName.TryAssign(TreeProfile));
}

struct Meadow {
    explicit Meadow(WorldKind kind = WorldKind::Game) noexcept
        : isPublished(plants.AddType(GrassType, FillScaledGrass) &&
                      plants.AddType(TreeType, FillScaledTree) && plants.cooked.Publish()),
          rig(plants, kind) {
        REQUIRE(isPublished && rig.isReady);
    }

    PlantAssets plants{0x464f4c33ull};
    bool isPublished = false;
    FoliageWorldRig rig;
};

// 배율 density에서 남아야 하는 식생의 묶음 안 번호다. removed는 없앤 식생이다.
Array<uint32> Expected(Allocator& allocator, float density, uint32 removed) noexcept {
    Array<uint32> kept(allocator);
    for (uint32 index = 0; index < PlantCount; ++index) {
        const uint16 variation =
            FoliageVariation::Of(IntVec2(0, 0), asset_test::FixedId(GrassType), index + 1);
        if (index != removed && FoliageVariation::IsKept(variation, density)) {
            CHECK(kept.TryPushBack(index));
        }
    }

    return kept;
}

bool IsSame(const Array<uint32>& left, const Array<uint32>& right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

// 보이는 인스턴스마다의 난수가 그 식생의 것인지다.
bool HasOwnRandoms(FoliageWorldRig& rig, ObjectHandle part) noexcept {
    const Array<uint32> shown = rig.Shown(part);
    bool isOwn = true;
    rig.Look(part, [&](const FoliageInstancedStaticMeshComponent& value) noexcept {
        isOwn = value.PerInstanceRandoms().Size() == shown.Size();
        for (usize index = 0; isOwn && index < shown.Size(); ++index) {
            const uint16 variation = FoliageVariation::Of(
                IntVec2(0, 0), asset_test::FixedId(GrassType), shown[index] + 1);
            isOwn = value.PerInstanceRandoms()[index] == FoliageVariation::Random(variation);
        }
    });
    return isOwn;
}

constexpr uint32 NothingRemoved = PlantCount;

} // namespace

TEST(Foliage_DensityScaleKeepsTheSamePlants) {
    Meadow meadow;
    FoliageWorldRig& rig = meadow.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, PlantCount);
    const uint32 tree = rig.AddPlants(cell, TreeType, PlantCount);
    REQUIRE(rig.Settle());
    CHECK(rig.Count(rig.Part(cell, grass)) == static_cast<int32>(PlantCount));

    REQUIRE(rig.config.Execute("foliage.density_scale 0.4") && rig.Tick());
    const ObjectHandle part = rig.Part(cell, grass);
    CHECK(IsSame(rig.Shown(part), Expected(rig.allocator, 0.4f, NothingRemoved)));
    CHECK(HasOwnRandoms(rig, part));
    // 충돌이 있으면 서버와 클라이언트가 달라지므로 듣지 않는다.
    CHECK(rig.Count(rig.Part(cell, tree)) == static_cast<int32>(PlantCount));

    // 칠하는 동안에는 모두 보인다.
    rig.Foliage().SetDensityScalingPaused(true);
    CHECK(rig.Foliage().IsDensityScalingPaused() && rig.Foliage().HasPendingInstances());
    REQUIRE(rig.Tick());
    CHECK(rig.Count(rig.Part(cell, grass)) == static_cast<int32>(PlantCount));
    rig.Foliage().SetDensityScalingPaused(false);
    REQUIRE(rig.config.Execute("foliage.density_scale 0") && rig.Tick());
    CHECK(rig.Parts(cell, grass).IsEmpty() && rig.Parts(cell, tree).Size() == 1);
}

// 충돌이 없어도 길찾기에 늘 드는 식생은 줄이지 않는다.
TEST(Foliage_DensityScaleKeepsNavigablePlants) {
    PlantAssets plants(0x464f4c38ull);
    REQUIRE(plants.AddType(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        FillScaledGrass(type);
        type.navigationGeometryExport = NavigationGeometryExport::Always;
    }) && plants.cooked.Publish());
    FoliageWorldRig rig(plants, WorldKind::Game);
    REQUIRE(rig.isReady);
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 block = rig.AddPlants(cell, GrassType, PlantCount);
    REQUIRE(rig.config.Execute("foliage.density_scale 0.4") && rig.Settle());
    CHECK(rig.Count(rig.Part(cell, block)) == static_cast<int32>(PlantCount));
}

TEST(Foliage_RemovedPlantStaysAwayAndLeavesTheRest) {
    Meadow meadow;
    FoliageWorldRig& rig = meadow.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, PlantCount);
    REQUIRE(rig.config.Execute("foliage.density_scale 0.8") && rig.Settle());
    const ObjectHandle part = rig.Part(cell, grass);
    const auto place = rig.Foliage().FindInstance(part, 7);
    REQUIRE(place.HasValue());
    const uint32 removed = place->index;
    const int32 before = rig.Count(part);
    REQUIRE(rig.Foliage().RemoveInstance(part, 7));
    CHECK(rig.Count(part) == before - 1 && HasOwnRandoms(rig, part));
    // 끝의 식생이 빈 번호로 온다.
    CHECK(rig.Foliage().FindInstance(part, 7)->index != removed);

    REQUIRE(rig.config.Execute("foliage.density_scale 1") && rig.Tick());
    CHECK(IsSame(rig.Shown(rig.Part(cell, grass)), Expected(rig.allocator, 1.0f, removed)));
    REQUIRE(rig.config.Execute("foliage.density_scale 0.8") && rig.Tick());
    CHECK(IsSame(rig.Shown(rig.Part(cell, grass)), Expected(rig.allocator, 0.8f, removed)));
    CHECK(HasOwnRandoms(rig, rig.Part(cell, grass)));
}

TEST(Foliage_RemoveInstanceRejectsWrongRequests) {
    Meadow meadow;
    FoliageWorldRig& rig = meadow.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 tree = rig.AddPlants(cell, TreeType, 2);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(cell, tree);
    CHECK(rig.Foliage().RemoveInstance(part, 2).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.Foliage().RemoveInstance(part, -1).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.Foliage().RemoveInstance(cell, 0).Error() == ErrorCode::NotFound);
    CHECK(rig.Count(part) == 2);

    Meadow edited(WorldKind::Editor);
    const ObjectHandle editedCell = edited.rig.AddCell(IntVec2(0, 0));
    const uint32 editedTree = edited.rig.AddPlants(editedCell, TreeType, 2);
    REQUIRE(edited.rig.Settle());
    const ObjectHandle editedPart = edited.rig.Part(editedCell, editedTree);
    CHECK(edited.rig.Foliage().RemoveInstance(editedPart, 0).Error() == ErrorCode::Unsupported);
    CHECK(edited.rig.Count(editedPart) == 2);
}

TEST(Foliage_CollidingBlocksDoNotWaitForTheFrameBudget) {
    Meadow meadow;
    FoliageWorldRig& rig = meadow.rig;
    REQUIRE(rig.config.Execute("foliage.max_instances_per_frame 3"));
    const ObjectHandle first = rig.AddCell(IntVec2(0, 0));
    const ObjectHandle second = rig.AddCell(IntVec2(1, 0));
    const uint32 grass = rig.AddPlants(first, GrassType, 5);
    REQUIRE(rig.AddPlants(second, GrassType, 5) == grass);
    const uint32 tree = rig.AddPlants(second, TreeType, 5);
    REQUIRE(rig.LoadAndPlace());
    // 묶음 하나는 한도를 넘어도 한 번에 만든다.
    CHECK(rig.Parts(first, grass).Size() == 1 && rig.Parts(second, grass).IsEmpty());
    CHECK(rig.Parts(second, tree).Size() == 1);
    CHECK(rig.Foliage().HasPendingInstances() && !rig.world->IsLoadSettled());
    REQUIRE(rig.Tick());
    CHECK(rig.Parts(second, grass).Size() == 1 && !rig.Foliage().HasPendingInstances());
}

TEST(Foliage_CullDistanceScaleReachesShownPlants) {
    Meadow meadow;
    FoliageWorldRig& rig = meadow.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, 2);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(cell, grass);
    REQUIRE(rig.config.Execute("foliage.cull_distance_scale 0.5") && rig.Tick());
    CHECK(rig.Part(cell, grass) == part);
    rig.Look(part, [](const FoliageInstancedStaticMeshComponent& value) noexcept {
        CHECK(value.InstanceStartCullDistance() == 500 && value.InstanceEndCullDistance() == 1500);
    });
}

TEST(Foliage_DiscardOnLoadReachesOnlyLaterCellsOfGames) {
    Meadow meadow;
    FoliageWorldRig& rig = meadow.rig;
    const ObjectHandle early = rig.AddCell(IntVec2(0, 0));
    const uint32 tree = rig.AddPlants(early, TreeType, 2);
    REQUIRE(rig.Settle() && rig.config.Execute("foliage.discard_on_load true"));
    const ObjectHandle late = rig.AddCell(IntVec2(1, 0));
    REQUIRE(rig.AddPlants(late, TreeType, 2) == tree);
    REQUIRE(rig.Settle());
    CHECK(rig.Count(rig.Part(early, tree)) == 2 && rig.Parts(late, tree).IsEmpty());

    Meadow edited(WorldKind::Editor);
    REQUIRE(edited.rig.config.Execute("foliage.discard_on_load true"));
    const ObjectHandle cell = edited.rig.AddCell(IntVec2(0, 0));
    const uint32 shown = edited.rig.AddPlants(cell, TreeType, 2);
    REQUIRE(edited.rig.Settle());
    CHECK(edited.rig.Count(edited.rig.Part(cell, shown)) == 2);
}

} // namespace rocks::test::foliage_density_tests_file
#endif
