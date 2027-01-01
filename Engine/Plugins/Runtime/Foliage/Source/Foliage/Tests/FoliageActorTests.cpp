// Actor로 놓는 식생의 시험(Docs/Design/Foliage 9.9절): 타입 에셋, 칸의 Actor 표, 편집 World가
// Actor와 식생을 잇고 Outliner에서 빼는 것.
#include "FoliageDisplayTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Foliage/Cells/FoliageCellEditData.h>
#include <World/SceneComponent.generated.h>

namespace rocks::test::foliage_actor_tests_file {

namespace {

using namespace rocks::test::foliage_display;

constexpr Guid ActorId(uint64 number) noexcept {
    return Guid{0x464f4c4143544full, number};
}

SoftObjectRef<FoliageType> TypeNumbered(uint64 id) noexcept {
    SoftObjectRef<FoliageType> type(FoliageAllocator());
    CHECK(type.TryAssign(asset_test::FixedId(id), StringView()));
    return type;
}

// World 밖의 칸이다. 묶음마다 인스턴스 셋(번호 1, 2, 3)을 갖는다.
struct ActorTable {
    explicit ActorTable(uint32 blocks) noexcept {
        const FoliageInstance instances[3] = {};
        Array<uint32> ids(allocator);
        for (uint32 block = 0; block < blocks; ++block) {
            REQUIRE(cell.FindOrAddType(TypeNumbered(block + 1)));
            REQUIRE(cell.AddInstances(block, Span<const FoliageInstance>(instances), ids));
        }
    }

    Result<void> Set(uint32 block, Span<const FoliageInstanceActor> actors) noexcept {
        return cell.SetActors(block, actors);
    }

    SystemAllocator allocator;
    FoliageCellComponent cell{allocator};
};

// 덤불을 Actor로 놓는 편집 World와 칸 하나다.
struct ActorGarden {
    explicit ActorGarden(WorldKind kind = WorldKind::Editor) noexcept
        : isPublished(plants.AddType(GrassType, [](FoliageTypeStaticMesh&) noexcept {}) &&
                      plants.AddActorType(BushType, ClassRef<Actor>::Of<Actor>()) &&
                      plants.cooked.Publish()),
          rig(plants, kind) {
        REQUIRE(isPublished && rig.isReady);
        cell = rig.AddCell(IntVec2(0, 0));
    }

    // 뿌리 컴포넌트가 있는 Actor를 놓는다.
    ObjectHandle Spawn(uint64 number) noexcept {
        SpawnParams params;
        params.entityGuid = ActorId(number);
        auto actor = rig.world->SpawnActorDeferred<Actor>(params);
        if (!actor) {
            CHECK(actor);
            return {};
        }

        auto root = rig.world->AddComponent<SceneComponent>(actor.Value());
        CHECK(root && rig.world->With<Actor>(actor.Value(), [&root](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        }) && rig.world->FinishSpawning(actor.Value()));
        return actor.Value();
    }

    void Link(uint32 block, uint32 id, Guid actor) noexcept {
        const FoliageInstanceActor row{id, actor};
        CHECK(rig.world->With<FoliageCellComponent>(
            cell, [&](FoliageCellComponent& component) noexcept {
                return component.SetActors(block, Span<const FoliageInstanceActor>(&row, 1));
            }));
    }

    bool IsListed(ObjectHandle actor) noexcept {
        bool listed = false;
        CHECK(rig.world->With<Actor>(actor, [&listed](const Actor& value) noexcept {
            listed = value.IsListedInOutliner();
        }));
        return listed;
    }

    FoliageLogs logs;
    PlantAssets plants{0x464f4c33ull};
    bool isPublished = false;
    FoliageWorldRig rig;
    ObjectHandle cell;
};

} // namespace

TEST(Foliage_ActorTypeNeedsAClass) {
    SystemAllocator allocator;
    FoliageTypeActor type(allocator);
    CHECK(type.density == 10.0f && type.radius == 500.0f && type.attachToBase);
    CHECK(type.ValidateValues().Error() == ErrorCode::InvalidArgument);
    type.actorClass = ClassRef<Actor>::Of<Actor>();
    CHECK(type.ValidateValues() && type.ValidatePlacement());
}

TEST(Foliage_CellKeepsActorsInOrder) {
    ActorTable table(2);
    CHECK(table.cell.ActorsRevision() == 0 && table.cell.InstanceCount(1) == 3);
    REQUIRE(table.Set(1, Span<const FoliageInstanceActor>({{2, ActorId(12)}})));
    const uint64 first = table.cell.ActorsRevision();
    CHECK(first != 0);
    REQUIRE(table.Set(0, Span<const FoliageInstanceActor>({{1, ActorId(1)}, {3, ActorId(3)}})));
    REQUIRE(table.Set(1, Span<const FoliageInstanceActor>({{1, ActorId(11)}, {2, ActorId(22)}})));
    CHECK(table.cell.ActorsRevision() > first);
    const Span<const FoliageActorRef> rows = table.cell.Actors();
    REQUIRE(rows.Size() == 4);
    CHECK(rows[0].block == 0 && rows[0].id == 1 && rows[1].block == 0 && rows[1].id == 3);
    CHECK(rows[2].block == 1 && rows[2].id == 1 && rows[3].block == 1 && rows[3].id == 2);
    CHECK(table.cell.FindActor(1, 2) == ActorId(22) && table.cell.FindActor(0, 3) == ActorId(3));
    CHECK(table.cell.FindActor(0, 2) == Guid{} && table.cell.FindActor(2, 1) == Guid{});

    // Actor가 0인 줄은 빠진다. 없던 줄이면 그대로다.
    REQUIRE(table.Set(0, Span<const FoliageInstanceActor>({{1, Guid{}}, {2, Guid{}}})));
    CHECK(table.cell.Actors().Size() == 3 && table.cell.FindActor(0, 1) == Guid{});
}

TEST(Foliage_CellActorFailuresChangeNothing) {
    ActorTable table(1);
    REQUIRE(table.Set(0, Span<const FoliageInstanceActor>({{1, ActorId(1)}})));
    const uint64 before = table.cell.ActorsRevision();
    CHECK(table.Set(1, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Set(0, Span<const FoliageInstanceActor>({{2, ActorId(2)}, {1, ActorId(3)}}))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(table.Set(0, Span<const FoliageInstanceActor>({{2, ActorId(2)}, {2, ActorId(3)}}))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(table.Set(0, Span<const FoliageInstanceActor>({{2, ActorId(2)}, {9, ActorId(3)}}))
              .Error() == ErrorCode::NotFound);
    CHECK(table.Set(0, {}));
    CHECK(table.cell.ActorsRevision() == before && table.cell.Actors().Size() == 1);
}

// 식생을 지우면 그 줄도 빠지고, 타입의 번호가 바뀌면 줄이 따라간다.
TEST(Foliage_CellActorsFollowInstancesAndTypes) {
    ActorTable table(3);
    for (uint32 block = 0; block < 3; ++block) {
        REQUIRE(table.Set(block, Span<const FoliageInstanceActor>({{1, ActorId(10 * block + 1)},
                                                                   {2, ActorId(10 * block + 2)},
                                                                   {3, ActorId(10 * block + 3)}})));
    }

    const uint64 before = table.cell.ActorsRevision();
    REQUIRE(table.cell.RemoveInstances(2, Span<const uint32>({3, 1})));
    CHECK(table.cell.ActorsRevision() > before && table.cell.Actors().Size() == 7);
    CHECK(table.cell.FindActor(2, 1) == Guid{} && table.cell.FindActor(2, 2) == ActorId(22));
    REQUIRE(table.cell.RemoveInstances(1, Span<const uint32>({1, 2, 3})));
    FoliageCellEditData data;
    REQUIRE(table.cell.CopyEditData(data));
    auto removed = data.RemoveUnused();
    CHECK(removed && removed.Value() == 1 && table.cell.SwapEditData(data));
    CHECK(table.cell.Actors().Size() == 4 && data.actors.Size() == 4);
    CHECK(table.cell.FindActor(0, 3) == ActorId(3) && table.cell.FindActor(1, 2) == ActorId(22));
}

// Actor 타입의 식생은 그리지 않고 알리지도 않는다. 게임의 Actor는 레벨이 갖는다.
TEST(Foliage_DisplayDrawsNoActorPlants) {
    for (const WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        ActorGarden garden(kind);
        FoliageWorldRig& rig = garden.rig;
        const uint32 bush = rig.AddPlants(garden.cell, BushType, 2);
        const uint32 grass = rig.AddPlants(garden.cell, GrassType, 3);
        REQUIRE(rig.Settle() && rig.Settle());
        CHECK(rig.Parts(garden.cell, bush).IsEmpty());
        CHECK(rig.Count(rig.Part(garden.cell, grass)) == 3);
        CHECK(!rig.Foliage().HasPendingInstances() && rig.world->IsLoadSettled());
        CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
    }
}

// 식생이 없는 타입은 읽지 않으므로 없는 에셋이어도 알리지 않는다.
TEST(Foliage_DisplayReadsNoTypeOfEmptyBlock) {
    ActorGarden garden;
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, MissingType, 1);
    REQUIRE(rig.world->With<FoliageCellComponent>(
        garden.cell, [block](FoliageCellComponent& component) noexcept {
            return component.RemoveInstances(block, Span<const uint32>({1}));
        }));
    REQUIRE(rig.Settle() && rig.Settle());
    CHECK(!rig.Foliage().HasPendingInstances() && garden.logs.Warnings() == 0);
    (void)rig.AddPlants(garden.cell, MissingType, 1);
    REQUIRE(rig.Settle() && rig.Settle());
    CHECK(garden.logs.Warnings() == 1);
}

TEST(Foliage_DisplayLinksActorsToPlants) {
    ActorGarden garden;
    FoliageWorldRig& rig = garden.rig;
    const uint32 bush = rig.AddPlants(garden.cell, BushType, 2);
    const ObjectHandle first = garden.Spawn(1);
    const ObjectHandle other = garden.Spawn(9);
    garden.Link(bush, 1, ActorId(1));
    // 둘째의 Actor는 아직 World에 없다.
    garden.Link(bush, 2, ActorId(2));
    CHECK(rig.Foliage().FindActor(garden.cell, bush, 1) == first);
    CHECK(rig.Foliage().FindActor(garden.cell, bush, 2).IsNull());
    CHECK(garden.IsListed(first) && !rig.Foliage().FindActorInstance(first).HasValue());

    REQUIRE(rig.Tick());
    CHECK(!garden.IsListed(first) && garden.IsListed(other));
    const auto place = rig.Foliage().FindActorInstance(first);
    CHECK(place.HasValue() && place->cell == garden.cell && place->block == bush &&
          place->id == 1 && place->index == 0);
    CHECK(!rig.Foliage().FindActorInstance(other).HasValue());

    // 충돌 질의가 주는 컴포넌트로도 찾는다.
    ObjectHandle root;
    REQUIRE(rig.world->With<Actor>(
        first, [&root](const Actor& actor) noexcept { root = actor.RootComponent(); }));
    const auto byComponent = rig.Foliage().FindInstance(root, 0);
    CHECK(byComponent.HasValue() && byComponent->id == 1 && byComponent->block == bush);

    // 늦게 나타난 Actor도 다음 Tick에 이어진다.
    const ObjectHandle second = garden.Spawn(2);
    REQUIRE(rig.Tick());
    CHECK(!garden.IsListed(second) && rig.Foliage().FindActorInstance(second).HasValue());
    CHECK(rig.Foliage().FindActor(garden.cell, bush, 2) == second);
}

// 식생에서 뺀 Actor는 보통 Actor로 돌아간다. 칸이 없어질 때도 같다.
TEST(Foliage_DisplayListsActorsOfRemovedPlants) {
    ActorGarden garden;
    FoliageWorldRig& rig = garden.rig;
    const uint32 bush = rig.AddPlants(garden.cell, BushType, 2);
    const ObjectHandle first = garden.Spawn(1);
    const ObjectHandle second = garden.Spawn(2);
    garden.Link(bush, 1, ActorId(1));
    garden.Link(bush, 2, ActorId(2));
    REQUIRE(rig.Tick() && !garden.IsListed(first) && !garden.IsListed(second));
    REQUIRE(rig.world->With<FoliageCellComponent>(
        garden.cell, [bush](FoliageCellComponent& component) noexcept {
            return component.RemoveInstances(bush, Span<const uint32>({1}));
        }));
    CHECK(!rig.Foliage().FindActorInstance(first).HasValue());
    REQUIRE(rig.Tick());
    CHECK(garden.IsListed(first) && !garden.IsListed(second));

    REQUIRE(rig.world->DestroyActor(rig.OwnerOf(garden.cell)));
    REQUIRE(rig.Tick() && rig.Tick());
    CHECK(garden.IsListed(second) && !rig.Foliage().FindActorInstance(second).HasValue());
}

} // namespace rocks::test::foliage_actor_tests_file
#endif
