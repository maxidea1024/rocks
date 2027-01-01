// 놓은 식생을 화면과 충돌로 만드는 시험(Docs/Design/Foliage 8.5절): 묶음마다의 컴포넌트와 값, 한
// 컴포넌트의 한도, 타입이 준비되는 때, 다시 저장하거나 없는 타입, 칸을 지우고 되돌리기와 옮기기.
#include "FoliageDisplayTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Foliage/Cells/FoliageVariation.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Level.generated.h>

namespace rocks::test::foliage_display_tests_file {

namespace {

using namespace rocks::test::foliage_display;

// 풀은 충돌이 없고 나무는 있다.
void FillGrass(FoliageTypeStaticMesh& type) noexcept {
    type.startCullDistance = 5000;
    type.endCullDistance = 9000;
    type.castShadow = false;
}

void FillTree(FoliageTypeStaticMesh& type) noexcept {
    CHECK(type.collisionProfileName.TryAssign(TreeProfile));
    type.mobility = ComponentMobility::Movable;
}

struct Garden {
    explicit Garden(WorldKind kind = WorldKind::Game) noexcept
        : isPublished(plants.AddType(GrassType, FillGrass) && plants.AddType(TreeType, FillTree) &&
                      plants.cooked.Publish()),
          rig(plants, kind) {
        REQUIRE(isPublished && rig.isReady);
    }

    FoliageLogs logs;
    PlantAssets plants{0x464f4c31ull};
    bool isPublished = false;
    FoliageWorldRig rig;
};

usize Transients(World& world) noexcept {
    usize count = 0;
    CHECK(world.With<Level>(world.PersistentLevel(), [&](Level& level) noexcept {
        for (const ObjectHandle actor : level.SpawnedActors()) {
            count += world.IsTransientActor(actor) ? 1 : 0;
        }
    }));
    return count;
}

// 스냅샷의 외부 참조는 모두 import로 쓴다(에디터의 삭제 되돌리기와 같다).
struct ImportAll final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

// actor를 지우고 같은 handle로 되살린다. 지워진 사이에 between을 부른다.
template <class Between>
void DestroyAndRestore(World& world, ObjectHandle actor, Between&& between) noexcept {
    SystemAllocator allocator;
    Array<ObjectHandle> nodes(allocator);
    REQUIRE(world.CollectSubtree(actor, nodes));
    ImportAll hooks;
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.hooks = &hooks;
    auto saved =
        SaveObjectGraphSet(allocator, world.Objects(), world.Access(), nodes.View(), options);
    REQUIRE(saved);
    Array<ObjectHandle> imports(allocator);
    for (const GraphExternal& external : saved.Value().Externals()) {
        REQUIRE(imports.TryPushBack(external.target));
    }

    ObjectSlotHold hold;
    REQUIRE(world.DestroyActor(actor, hold));
    REQUIRE(world.Settle());
    // between의 Tick이 수거를 시작하면 여기서는 수거할 수 없다.
    REQUIRE(world.Objects().Collect(world.Access()));
    between();
    // 0번은 WorldSettings다.
    auto restored =
        world.RestoreActor(world.PersistentLevel(), saved.Value().Bytes(), imports.View(), hold, 1);
    CHECK(restored && restored.Value() == actor);
    hold.Release();
}

} // namespace

TEST(Foliage_CellCollectsInstances) {
    Garden garden;
    const ObjectHandle cell = garden.rig.AddCell(IntVec2(3, -1));
    REQUIRE(garden.rig.AddPlants(cell, GrassType, 3) == 0);
    Array<FoliagePlacedInstance> placed(garden.rig.allocator);
    REQUIRE(garden.rig.world->With<FoliageCellComponent>(
        cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            CHECK(component.RemoveInstances(0, Span<const uint32>({2})));
            return component.CollectInstances(0, IntVec2(3, -1), placed);
        }));
    REQUIRE(placed.Size() == 2);
    const AssetId type = asset_test::FixedId(GrassType);
    CHECK(placed[0].variation == FoliageVariation::Of(IntVec2(3, -1), type, 1));
    CHECK(placed[1].variation == FoliageVariation::Of(IntVec2(3, -1), type, 3));
    CHECK(placed[1].position == Vector3<float>(20.0f, 0.0f, 0.0f));
    REQUIRE(garden.rig.world->With<FoliageCellComponent>(
        cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            return component.CollectInstances(1, IntVec2(3, -1), placed);
        }));
    CHECK(placed.IsEmpty());
}

TEST(Foliage_DisplayPlacesEachBlockWithItsTypeValues) {
    Garden garden;
    FoliageWorldRig& rig = garden.rig;
    CHECK(rig.world->IsLoadSettled());
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0), Vec3d(6400.0, 6400.0, 0.0));
    const uint32 grass = rig.AddPlants(cell, GrassType, 5);
    const uint32 tree = rig.AddPlants(cell, TreeType, 2);
    // 타입을 다 읽기 전에는 아무것도 없다.
    REQUIRE(rig.Tick());
    CHECK(rig.Parts(cell, grass).IsEmpty() && rig.Foliage().HasPendingInstances());
    CHECK(!rig.world->IsLoadSettled());

    REQUIRE(rig.Settle());
    CHECK(!rig.Foliage().HasPendingInstances() && rig.world->IsLoadSettled());
    const ObjectHandle grassPart = rig.Part(cell, grass);
    const ObjectHandle treePart = rig.Part(cell, tree);
    REQUIRE(!grassPart.IsNull() && !treePart.IsNull());
    rig.Look(grassPart, [&](const FoliageInstancedStaticMeshComponent& part) noexcept {
        CHECK(part.GetInstanceCount() == 5);
        CHECK(part.InstanceStartCullDistance() == 5000 && part.InstanceEndCullDistance() == 9000);
        CHECK(part.GetStaticMesh().asset == asset_test::FixedId(PlantMesh));
        CHECK(!part.IsCollisionEnabled() && !part.IsSelectable());
        CHECK(part.Mobility() == ComponentMobility::Static);
        auto third = part.GetInstanceTransform(2, true);
        CHECK(third && third.Value().translation == Vec3d(6420.0, 6400.0, 0.0));
        REQUIRE(part.PerInstanceRandoms().Size() == 5);
        const uint16 variation =
            FoliageVariation::Of(IntVec2(0, 0), asset_test::FixedId(GrassType), 3);
        CHECK(part.PerInstanceRandoms()[2] == FoliageVariation::Random(variation));
    });
    rig.Look(treePart, [&](const FoliageInstancedStaticMeshComponent& part) noexcept {
        CHECK(part.GetInstanceCount() == 2 && part.IsCollisionEnabled());
        CHECK(part.Mobility() == ComponentMobility::Movable);
    });

    const auto place = rig.Foliage().FindInstance(treePart, 1);
    REQUIRE(place.HasValue());
    CHECK(place->cell == cell && place->block == tree && place->index == 1 && place->id == 2);
    CHECK(!rig.Foliage().FindInstance(treePart, 2).HasValue());
    // 게임에서는 식생 번호로 찾지 않는다.
    CHECK(!rig.Foliage().FindDisplayed(cell, tree, 2).HasValue());
    CHECK(!rig.Foliage().FindInstance(cell, 0).HasValue());

    // 칸마다 저장하지 않는 액터 하나다.
    CHECK(rig.OwnerOf(grassPart) == rig.OwnerOf(treePart));
    CHECK(rig.world->IsTransientActor(rig.OwnerOf(grassPart)) && Transients(*rig.world) == 1);
    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

TEST(Foliage_DisplayRebuildsOnlyTheChangedBlock) {
    Garden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, 5);
    const uint32 tree = rig.AddPlants(cell, TreeType, 2);
    REQUIRE(rig.Settle());
    const ObjectHandle treePart = rig.Part(cell, tree);
    const auto firstId = [&]() noexcept {
        PrimitiveInstanceId id;
        rig.Look(treePart, [&](const FoliageInstancedStaticMeshComponent& part) noexcept {
            auto found = part.GetInstanceId(0);
            CHECK(found);
            id = found ? found.Value() : PrimitiveInstanceId{};
        });
        return id;
    };
    const PrimitiveInstanceId before = firstId();
    (void)rig.AddPlants(cell, GrassType, 4);
    REQUIRE(rig.Tick());
    CHECK(rig.Count(rig.Part(cell, grass)) == 9);
    CHECK(rig.Part(cell, tree) == treePart && firstId() == before);

    // 모두 지운 묶음은 컴포넌트가 없다.
    REQUIRE(rig.world->With<FoliageCellComponent>(
        cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            return component.RemoveInstances(tree, Span<const uint32>({1, 2}));
        }));
    REQUIRE(rig.Tick());
    CHECK(rig.Parts(cell, tree).IsEmpty() && rig.Count(rig.Part(cell, grass)) == 9);
}

TEST(Foliage_DisplaySplitsLargeBlocks) {
    constexpr usize PartLimit = 65536;
    Garden garden;
    FoliageWorldRig& rig = garden.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, PartLimit);
    REQUIRE(rig.Settle());
    CHECK(rig.Count(rig.Part(cell, grass)) == static_cast<int32>(PartLimit));

    (void)rig.AddPlants(cell, GrassType, 1);
    REQUIRE(rig.Tick());
    const Array<ObjectHandle> parts = rig.Parts(cell, grass);
    REQUIRE(parts.Size() == 2);
    CHECK(rig.Count(parts[0]) == static_cast<int32>(PartLimit) && rig.Count(parts[1]) == 1);
    const auto last = rig.Foliage().FindInstance(parts[1], 0);
    CHECK(last.HasValue() && last->index == PartLimit && last->id == PartLimit + 1);
}

// 식생을 지우고 아직 다시 놓지 않은 동안에도 보이는 인스턴스와 식생이 바르게 이어진다.
TEST(Foliage_DisplayFindsPlantsByIdBetweenTicks) {
    Garden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, 5);
    CHECK(!rig.Foliage().FindDisplayed(cell, grass, 3).HasValue());
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(cell, grass);
    const auto shown = rig.Foliage().FindDisplayed(cell, grass, 3);
    CHECK(shown.HasValue() && shown->component == part && shown->index == 2);

    constexpr uint32 Second = 2;
    REQUIRE(rig.world->With<FoliageCellComponent>(cell, [&](FoliageCellComponent& value) noexcept {
        return value.RemoveInstances(grass, Span<const uint32>(&Second, 1));
    }));
    CHECK(rig.Count(part) == 5 && !rig.Foliage().FindInstance(part, 1).HasValue());
    const auto third = rig.Foliage().FindInstance(part, 2);
    CHECK(third.HasValue() && third->id == 3 && third->index == 1);

    REQUIRE(rig.Tick());
    const auto moved = rig.Foliage().FindDisplayed(cell, grass, 3);
    CHECK(rig.Count(part) == 4 && moved.HasValue() && moved->index == 1);
    CHECK(!rig.Foliage().FindDisplayed(cell, grass, Second).HasValue());
    CHECK(!rig.Foliage().FindDisplayed(cell, grass + 1, 3).HasValue());
}

// 평소에는 집히지 않는다. 켜면 있던 컴포넌트와 그 뒤에 만든 것이 모두 집히고, 다시 만들지 않는다.
TEST(Foliage_DisplayIsPickableOnRequest) {
    Garden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const auto isPickable = [&](ObjectHandle part) noexcept {
        bool is = false;
        rig.Look(part, [&](const FoliageInstancedStaticMeshComponent& value) noexcept {
            is = value.IsSelectable();
        });
        return is;
    };
    const ObjectHandle first = rig.AddCell(IntVec2(0, 0));
    (void)rig.AddPlants(first, GrassType, 2);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(first, 0);
    CHECK(!isPickable(part));
    rig.Foliage().SetPickable(true);
    CHECK(isPickable(part));
    const ObjectHandle second = rig.AddCell(IntVec2(1, 0));
    (void)rig.AddPlants(second, GrassType, 2);
    REQUIRE(rig.Settle());
    CHECK(isPickable(rig.Part(second, 0)) && rig.Part(first, 0) == part);
    rig.Foliage().SetPickable(false);
    CHECK(!isPickable(part) && !isPickable(rig.Part(second, 0)));
}

TEST(Foliage_DisplayForgetsCellRemovedBeforeItsTypeIsReady) {
    Garden garden;
    FoliageWorldRig& rig = garden.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    (void)rig.AddPlants(cell, GrassType, 3);
    REQUIRE(rig.Tick());
    REQUIRE(rig.world->DestroyActor(rig.OwnerOf(cell)));
    REQUIRE(rig.Settle() && rig.Tick());
    CHECK(!rig.Foliage().HasPendingInstances() && Transients(*rig.world) == 0);
    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

// 기본은 충돌이 있는 식생만 길찾기에 든다. Always는 충돌 없이도 들고 Never는 충돌이 있어도 빠진다.
TEST(Foliage_DisplayNavigableGeometry) {
    constexpr uint64 GhostType = 0x7f2b;
    PlantAssets plants(0x464f4c37ull);
    REQUIRE(plants.AddType(GrassType, FillGrass) && plants.AddType(TreeType, FillTree));
    REQUIRE(plants.AddType(BushType, [](FoliageTypeStaticMesh& type) noexcept {
        type.navigationGeometryExport = NavigationGeometryExport::Always;
    }) && plants.AddType(GhostType, [](FoliageTypeStaticMesh& type) noexcept {
        FillTree(type);
        type.navigationGeometryExport = NavigationGeometryExport::Never;
    }) && plants.cooked.Publish());
    FoliageWorldRig rig(plants, WorldKind::Game);
    REQUIRE(rig.isReady);
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    struct Expected {
        uint64 type;
        bool isRelevant;
    };

    for (const Expected& entry : {Expected{GrassType, false}, Expected{TreeType, true},
                                  Expected{BushType, true}, Expected{GhostType, false}}) {
        const uint32 block = rig.AddPlants(cell, entry.type, 2);
        REQUIRE(rig.Settle());
        rig.Look(rig.Part(cell, block),
                 [&](const FoliageInstancedStaticMeshComponent& value) noexcept {
                     CHECK(value.IsNavigationRelevant() == entry.isRelevant);
                 });
    }
}

TEST(Foliage_DisplayFollowsResavedType) {
    PlantAssets resaved(0x464f4c32ull);
    REQUIRE(resaved.AddType(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        type.endCullDistance = 1234;
        CHECK(type.collisionProfileName.TryAssign(TreeProfile));
    }) && resaved.cooked.Publish());
    Garden garden;
    FoliageWorldRig& rig = garden.rig;
    const ObjectHandle first = rig.AddCell(IntVec2(0, 0));
    const ObjectHandle second = rig.AddCell(IntVec2(1, 0));
    (void)rig.AddPlants(first, GrassType, 3);
    (void)rig.AddPlants(second, GrassType, 4);
    REQUIRE(rig.Settle());
    REQUIRE(garden.plants.cooked.Save(resaved.cooked, GrassType) && rig.Settle() && rig.Settle());
    for (const ObjectHandle cell : {first, second}) {
        const ObjectHandle part = rig.Part(cell, 0);
        CHECK(rig.Count(part) == (cell == first ? 3 : 4));
        rig.Look(part, [](const FoliageInstancedStaticMeshComponent& value) noexcept {
            CHECK(value.InstanceStartCullDistance() == 0);
            CHECK(value.InstanceEndCullDistance() == 1234 && value.IsCollisionEnabled());
        });
    }

    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

TEST(Foliage_DisplayWarnsOnceAboutMissingType) {
    Garden garden;
    FoliageWorldRig& rig = garden.rig;
    ObjectHandle cells[2];
    for (int32 index = 0; index < 2; ++index) {
        cells[index] = rig.AddCell(IntVec2(index, 0));
        REQUIRE(rig.AddPlants(cells[index], MissingType, 2) == 0);
        REQUIRE(rig.AddPlants(cells[index], GrassType, 3) == 1);
    }

    REQUIRE(rig.Settle() && rig.Settle());
    for (const ObjectHandle cell : cells) {
        CHECK(rig.Parts(cell, 0).IsEmpty() && rig.Count(rig.Part(cell, 1)) == 3);
    }

    CHECK(!rig.Foliage().HasPendingInstances());
    CHECK(garden.logs.Warnings() == 1 && garden.logs.Errors() == 0);
}

TEST(Foliage_DisplaySurvivesDeletingAndRestoringCell) {
    Garden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, 3);
    REQUIRE(rig.Settle());
    const ObjectHandle shown = rig.OwnerOf(rig.Part(cell, grass));
    DestroyAndRestore(*rig.world, rig.OwnerOf(cell), [&]() noexcept {
        REQUIRE(rig.Tick());
        CHECK(!rig.world->GetActorLevel(shown) && Transients(*rig.world) == 0);
    });
    // 인스턴스는 레벨의 행이라 되돌리는 쪽이 따로 넣는다. 여기서는 새로 놓는다.
    REQUIRE(rig.AddPlants(cell, GrassType, 2) == grass);
    REQUIRE(rig.Settle());
    CHECK(rig.Count(rig.Part(cell, grass)) == 2 && Transients(*rig.world) == 1);
    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

// 게임의 칸은 움직이지 않으므로 편집 World에서 옮긴다.
TEST(Foliage_DisplayFollowsMovedAndHiddenCell) {
    Garden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 grass = rig.AddPlants(cell, GrassType, 2);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(cell, grass);
    const ObjectHandle shown = rig.OwnerOf(part);
    REQUIRE(rig.world->With<FoliageCellComponent>(
        cell, [](FoliageCellComponent& component) noexcept -> Result<void> {
            return component.SetRelativeTransform(
                Transform(Quatd::Identity(), Vec3d(0.0, 500.0, 0.0), Vec3d::One()));
        }));
    REQUIRE(rig.world->With<FoliageCellActor>(rig.OwnerOf(cell),
                                              [](FoliageCellActor& actor) noexcept -> Result<void> {
                                                  return actor.SetActorHiddenInGame(true);
                                              }));
    REQUIRE(rig.Tick());
    CHECK(rig.Part(cell, grass) == part && rig.world->IsActorHiddenInGame(shown));
    rig.Look(part, [](const FoliageInstancedStaticMeshComponent& value) noexcept {
        auto second = value.GetInstanceTransform(1, true);
        CHECK(second && second.Value().translation == Vec3d(10.0, 500.0, 0.0));
    });
}

} // namespace rocks::test::foliage_display_tests_file
#endif
