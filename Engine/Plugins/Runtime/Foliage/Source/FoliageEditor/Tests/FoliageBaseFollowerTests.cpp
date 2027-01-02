// 움직이거나 지워진 바닥을 식생이 따라가는 시험이다(Docs/Design/Foliage 12.2절, 12.9절 FL4b):
// 되돌리기 하나, 부모, 어긋난 바닥, 칸과 함께 옮기기, 고른 식생, Actor 식생, 지우기, 하지 않는 때.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageFollowTestSupport.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <Object/ConstructionContext.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/WorldCreationPermit.h>

namespace rocks::test::foliage_base_follower_tests_file {

namespace {

constexpr LogCategory LogFoliageFollowerTest{"FoliageFollowerTest"};

using namespace rocks::test::foliage_follow;

// 판에 풀을 칠해 둔 World다.
struct GrassGround {
    explicit GrassGround(double place = 1000.0) noexcept {
        plate = bench.surface.AddPlate(0.0, 0.0, 3000.0);
        REQUIRE(bench.PaintOnce(place, place) > 0);
    }

    StrokeBench bench;
    ObjectHandle plate;
};

const Vec3d Step(40.0, 30.0, 12.0);

// 되돌리기 하나로 actor의 이름만 바꾼다.
void RenameOnce(FollowRig& rig, ObjectHandle actor) noexcept {
    PropertyPathBuffer path;
    auto lease = rig.Current().Objects().Types().Acquire(ObjectTypeIdOf<Actor>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), Actor::LabelFieldName, path));
    const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
    editor::TransactionScope scope(rig.History(), "Rename");
    const auto rename = [](void* world, ObjectHandle object, uint32) noexcept {
        auto named = static_cast<World*>(world)->With<Actor>(
            object, [](Actor& value) noexcept { return value.SetLabel(StringView("Rock")); });
        return named ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                     : EditWrite{EditWriteState::NotWritten, false, named.Error()};
    };
    auto edited = EditObjects(
        rig.Current().Objects(), rig.Current().Access(),
        {Span<const ObjectHandle>(&actor, 1), Span<const EditItem>(items), EditOrigin::User},
        rename, &rig.Current());
    CHECK(edited && edited.Value().written == 1);
}

// component를 없애고 같은 이름으로 place에 다시 만든다. 스크립트의 생성 함수가 하는 일과 같다.
// 기록하지 않는다.
ObjectHandle Remake(FollowRig& rig, ObjectHandle component, const Transform& place) noexcept {
    World& world = rig.Current();
    const ObjectHandle owner = rig.OwnerOf(component);
    auto ref = world.MakeEntityRef(FoliageAllocator(), component);
    if (!ref || !world.DestroyComponent(component) || !rig.rig.bench.surface.rig.Tick()) {
        return {};
    }

    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return {};
    }

    auto context = permit.Value().CreateContext(FoliageAllocator());
    if (!context) {
        return {};
    }

    auto made = context.Value()->Create<SceneComponent>(ObjectTypeIdOf<SceneComponent>(), owner,
                                                        ref.Value().subPath.View());
    if (!made) {
        return {};
    }

    const ObjectHandle handle = made.Value();
    RootRef<Object> held[1];
    const Span<const ObjectHandle> roots(&handle, 1);
    const bool isAdded = world.PrepareComponentCluster(*context.Value(), owner, roots) &&
                         context.Value()->Commit(roots, held) &&
                         world.AdoptComponents(owner, Span<RootRef<Object>>(held)) &&
                         world.With<SceneComponent>(handle,
                                                    [&place](SceneComponent& value) noexcept {
                                                        return value.SetRelativeTransform(place);
                                                    }) &&
                         world.FinishAddingComponent(handle);
    return isAdded ? handle : ObjectHandle{};
}

// 칸 count개를 만들고 칸마다 바닥 ground의 줄 하나와 식생 하나를 둔다.
void AddDistantCells(World& world, const FoliageBaseRef& ground, int32 count) noexcept {
    constexpr int32 Side = 64;
    for (int32 index = 0; index < count; ++index) {
        FoliageCellKey key;
        key.level = world.PersistentLevel();
        key.cell = IntVec2(100 + index % Side, 100 + index / Side);
        auto actor = FindOrCreateFoliageCell(world, key);
        REQUIRE(actor);
        ObjectHandle component;
        REQUIRE(world.With<FoliageCellActor>(actor.Value(), [&](FoliageCellActor& cell) noexcept {
            component = cell.FoliageHandle();
        }));
        REQUIRE(world.With<FoliageCellComponent>(
            component, [&](FoliageCellComponent& cell) noexcept -> Result<void> {
                auto base = cell.FindOrAddBase(ground);
                return base ? Result<void>::Success() : Result<void>::Failure(base.Error());
            }));
    }
}

} // namespace

// 바위와 식생이 되돌리기 하나로 함께 오간다. 다른 것을 고친 Transaction에는 아무것도 더하지 않는다.
TEST(FoliageEditor_PlantsFollowInOneUndo) {
    GrassGround ground;
    FollowRig rig(ground.bench, ground.plate);
    rig.ShiftOnce(rig.plate, Step);
    CHECK(rig.History().UndoCount() == 1 && rig.HasMoved(Step));
    CHECK(rig.rig.Undo() && rig.IsUntouched());
    CHECK(rig.rig.Redo() && rig.HasMoved(Step));
    // 되돌린 뒤에 다시 옮겨도 차이만큼만 간다.
    CHECK(rig.rig.Undo());
    rig.ShiftOnce(rig.plate, Step * 2.0);
    CHECK(rig.HasMoved(Step * 2.0));

    const ObjectHandle other = ground.bench.surface.AddPlate(500.0, 9000.0);
    const Array<FoliageInstance> still = ground.bench.CopyAll();
    rig.ShiftOnce(other, Step);
    CHECK(IsSame(ground.bench.CopyAll(), still));
}

// 볼륨의 줄을 바꿔도 바닥은 그대로 따라간다.
TEST(FoliageEditor_PlantsFollowAfterAVolumeChange) {
    GrassGround ground;
    FollowRig rig(ground.bench, ground.plate);
    REQUIRE(OwnAll(rig.Current(), rig.keys, Guid{7, 7}));
    rig.ShiftOnce(rig.plate, Step);
    CHECK(rig.HasMoved(Step) && rig.rig.Undo() && rig.HasMoved(Vec3d::Zero()));
    FoliageVolumeChange change;
    change.cell = rig.keys[0].cell;
    change.volume = ValueOf(rig.Current(), rig.keys[0]).volume;
    change.before.entity = Guid{7, 7};
    REQUIRE(ApplyFoliageVolumeChange(rig.Current(), change, false));
    rig.ShiftOnce(rig.plate, Step);
    CHECK(rig.HasMoved(Step) && VolumeOf(rig.Current(), rig.keys[0]) == Guid{});
}

// 부모를 옮겨도 따라간다. 부모를 바꾸기만 하면 그대로다.
TEST(FoliageEditor_PlantsFollowTheParentOfTheirBase) {
    GrassGround ground;
    const ObjectHandle table = ground.bench.surface.AddPlate(-100.0, 0.0, 50.0);
    FollowRig rig(ground.bench, ground.plate);
    {
        editor::TransactionScope scope(rig.History(), "Attach");
        CHECK(editor::AttachRecorded(rig.History(), rig.Current(), rig.plate, table));
    }

    CHECK(rig.IsUntouched());
    rig.ShiftOnce(table, Step);
    CHECK(rig.HasMoved(Step) && rig.rig.Undo() && rig.IsUntouched());
}

// 기록 없이 어긋난 바닥은 두었다가, 그 바닥을 옮길 때 함께 맞춘다.
TEST(FoliageEditor_DriftedBaseIsCaughtUpWhenItMoves) {
    GrassGround ground;
    const ObjectHandle other = ground.bench.surface.AddPlate(500.0, 9000.0);
    FollowRig rig(ground.bench, ground.plate);
    rig.Drift(rig.plate, Vec3d(0.0, 0.0, 25.0));
    CHECK(rig.IsUntouched());
    rig.ShiftOnce(other, Step);
    CHECK(rig.IsUntouched());
    {
        // 어긋난 바위를 건드리기만 했다.
        editor::TransactionScope scope(rig.History(), "Touch");
        rig.Shift(rig.plate, Step);
        rig.Shift(rig.plate, Step * -1.0);
    }

    CHECK(rig.IsUntouched());
    // 이름만 바꾸었다.
    RenameOnce(rig, rig.OwnerOf(rig.plate));
    CHECK(rig.IsUntouched());
    rig.ShiftOnce(rig.plate, Step);
    CHECK(rig.HasMoved(Step + Vec3d(0.0, 0.0, 25.0)));
}

// 칸이 많은 레벨에서 다른 것을 고칠 때 드는 시간을 로그에 남긴다. 식생의 수는 상관없다. 첫 편집은
// 바닥을 모두 이름으로 찾는다.
TEST(FoliageEditor_ManyCellsDoNotSlowOtherEdits) {
    constexpr int32 CellCount = 4000;
    GrassGround ground;
    const ObjectHandle other = ground.bench.surface.AddPlate(500.0, 9000.0);
    FollowRig rig(ground.bench, ground.plate);
    const FoliageRowKey row = RowsOf(rig.Current(), rig.plate)[0];
    FoliageBaseRef base(FoliageAllocator());
    REQUIRE(rig.Current().With<FoliageCellComponent>(
        row.cell, [&](const FoliageCellComponent& cell) noexcept {
            return cell.Bases()[row.row].CopyTo(base);
        }));
    AddDistantCells(rig.Current(), base, CellCount);
    uint64 took[3] = {};
    for (uint64& each : took) {
        const uint64 started = platform::MonotonicNanoseconds();
        {
            editor::TransactionScope scope(rig.History(), "Move Other");
            rig.Shift(other, Step);
        }

        each = (platform::MonotonicNanoseconds() - started) / 1'000;
    }

    Log::Info(
        LogFoliageFollowerTest,
        "Editing beside {Count} foliage cells took {First} us, then {Second} us and {Third} us",
        CellCount, took[0], took[1], took[2]);
    CHECK(rig.History().UndoCount() == 3);
    CHECK(RowsOf(rig.Current(), rig.plate).Size() == static_cast<usize>(CellCount) + 1);
}

// 칸과 바위를 함께 옮기면 한 번만 움직인다.
TEST(FoliageEditor_CellAndBaseMoveTogether) {
    GrassGround ground;
    FollowRig rig(ground.bench, ground.plate);
    const ObjectHandle cell = rig.keys[0].cell;
    ObjectHandle root;
    REQUIRE(rig.Current().With<Actor>(
        rig.OwnerOf(cell), [&root](const Actor& actor) noexcept { root = actor.RootComponent(); }));
    {
        editor::TransactionScope scope(rig.History(), "Move Both");
        rig.Shift(root, Step);
        rig.Shift(rig.plate, Step);
    }

    CHECK(ground.bench.surface.rig.Tick() && rig.HasMoved(Step));
    for (const FoliageRowKey& row : RowsOf(rig.Current(), rig.plate)) {
        CHECK((StoredPlace(rig.Current(), row).translation - Step).Length() < Tolerance);
    }

    CHECK(rig.rig.Undo() && rig.IsUntouched());
}

// 칸을 넘은 식생은 고른 채로 남고, 되돌리면 고른 것도 돌아온다.
TEST(FoliageEditor_SelectedPlantsStaySelected) {
    GrassGround ground(0.0);
    FollowRig rig(ground.bench, ground.plate);
    auto chosen = FoliageSelection::Make(rig.keys.View());
    REQUIRE(chosen);
    rig.rig.selection->current = Move(chosen.Value());
    rig.ShiftOnce(rig.plate, Vec3d(60.0, 0.0, 0.0));
    const auto present = [&]() noexcept {
        Array<FoliageInstanceKey> keys(FoliageAllocator());
        CHECK(rig.rig.selection->current.AppendPresent(rig.Current(), keys));
        return keys.Size();
    };
    CHECK(rig.HasMoved(Vec3d(60.0, 0.0, 0.0)) && present() == rig.keys.Size());
    CHECK(rig.rig.Undo() && rig.IsUntouched() && present() == rig.keys.Size());
    CHECK(rig.rig.Redo() && present() == rig.keys.Size());
}

// 식생으로 놓은 Actor도 따라간다.
TEST(FoliageEditor_ActorPlantsFollow) {
    ActorBench actors;
    REQUIRE(actors.PaintOnce() == BrushCount);
    FollowRig rig(actors.bench, actors.plate);
    rig.ShiftOnce(rig.plate, Vec3d(60.0, 0.0, 8.0));
    CHECK(rig.HasMoved(Vec3d(60.0, 0.0, 8.0)) && actors.IsWhole());
    CHECK(rig.rig.Undo() && rig.IsUntouched() && actors.IsWhole());
    {
        editor::TransactionScope scope(rig.History(), "Delete");
        const ObjectHandle owner = rig.OwnerOf(rig.plate);
        CHECK(editor::DestroyActorsRecorded(rig.History(), rig.Current(),
                                            Span<const ObjectHandle>(&owner, 1)));
    }

    CHECK(actors.bench.surface.rig.Tick() && actors.bench.CountAll() == 0);
    CHECK(actors.CountActors() == 0 && rig.rig.Undo());
    CHECK(rig.IsUntouched() && actors.IsWhole());
}

// 바위의 Actor를 지우나 컴포넌트만 지우나 식생도 없어진다. 되살아난 바위도 다시 따라간다.
TEST(FoliageEditor_PlantsGoWithTheirBase) {
    GrassGround ground;
    // 뿌리가 아닌 판이다. 뿌리는 지울 수 없다.
    const ObjectHandle table = ground.bench.surface.AddPlate(-100.0, 0.0, 50.0);
    ObjectHandle tableOwner;
    REQUIRE(ground.bench.Current().With<Component>(
        table, [&](const Component& value) noexcept { tableOwner = value.GetOwner(); }));
    const ObjectHandle part = ground.bench.surface.AddPlate(50.0, 6000.0, 300.0, tableOwner);
    ground.plate = part;
    REQUIRE(ground.bench.surface.rig.Tick());
    const usize onPart = ground.bench.PaintOnce(6000.0, 0.0);
    REQUIRE(onPart > 0);
    FollowRig rig(ground.bench, ground.plate);
    const usize all = rig.keys.Size();
    {
        editor::TransactionScope scope(rig.History(), "Delete Component");
        CHECK(editor::DestroyComponentsRecorded(rig.History(), rig.Current(),
                                                Span<const ObjectHandle>(&part, 1)));
    }

    CHECK(ground.bench.CountAll() == all - onPart);
    CHECK(rig.rig.Undo() && rig.IsUntouched());
    {
        editor::TransactionScope scope(rig.History(), "Delete Actor");
        CHECK(editor::DestroyActorsRecorded(rig.History(), rig.Current(),
                                            Span<const ObjectHandle>(&tableOwner, 1)));
    }

    CHECK(ground.bench.CountAll() == all - onPart);
    CHECK(rig.rig.Undo() && rig.IsUntouched() && ground.bench.surface.rig.Tick());
    rig.ShiftOnce(part, Vec3d(0.0, 0.0, 15.0));
    usize moved = 0;
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        moved += IsNear(FootOf(rig.Current(), rig.keys[index]).z - rig.feet[index].z, 15.0) ? 1 : 0;
    }

    CHECK(moved == onPart);
}

// 식생을 고칠 수 없으면 볼륨을 지워도 그것이 심은 식생은 남는다. 고칠 수 있으면 같은 되돌리기에서
// 없어진다.
TEST(FoliageEditor_VolumePlantsNeedAWritableLevel) {
    GrassGround ground;
    World& world = ground.bench.Current();
    auto volume =
        world.SpawnActor<FoliageVolume>(SpawnParams::At(Transform{}, world.PersistentLevel()));
    REQUIRE(volume);
    const ObjectHandle doomed = volume.Value();
    REQUIRE(OwnAll(world, AllKeys(ground.bench), world.GetEntityId(doomed)));
    FollowRig rig(ground.bench, ground.plate);
    const auto destroy = [&]() noexcept {
        editor::TransactionScope scope(rig.History(), "Delete Volume");
        return editor::DestroyActorsRecorded(rig.History(), rig.Current(),
                                             Span<const ObjectHandle>(&doomed, 1))
            .IsOk();
    };
    rig.canWrite = false;
    CHECK(destroy() && rig.IsUntouched());
    CHECK(rig.rig.Undo() && rig.IsUntouched());
    rig.canWrite = true;
    CHECK(destroy() && ground.bench.CountAll() == 0);
    CHECK(rig.rig.Undo() && rig.IsUntouched());
}

// 볼륨의 식생이 여러 칸에 있어도 함께 없어진다. 볼륨과 바닥을 한 번에 지워도 되돌리기 하나다.
TEST(FoliageEditor_VolumeAndItsGroundGoTogether) {
    GrassGround ground;
    World& world = ground.bench.Current();
    REQUIRE(ground.bench.PaintOnce(-1000.0, -1000.0) > 0 && ground.bench.CountCells() > 1);
    auto volume =
        world.SpawnActor<FoliageVolume>(SpawnParams::At(Transform{}, world.PersistentLevel()));
    REQUIRE(volume && OwnAll(world, AllKeys(ground.bench), world.GetEntityId(volume.Value())));
    const usize owned = ground.bench.CountAll();
    const usize loose = ground.bench.PaintOnce(-1000.0, 1000.0);
    REQUIRE(loose > 0 && ground.bench.CountAll() == owned + loose);
    FollowRig rig(ground.bench, ground.plate);
    const auto destroy = [&](Span<const ObjectHandle> actors) noexcept {
        editor::TransactionScope scope(rig.History(), "Delete");
        return editor::DestroyActorsRecorded(rig.History(), rig.Current(), actors).IsOk();
    };
    const ObjectHandle both[] = {volume.Value(), rig.OwnerOf(ground.plate)};
    CHECK(destroy(Span<const ObjectHandle>(both, 1)) && ground.bench.CountAll() == loose);
    CHECK(rig.rig.Undo() && rig.IsUntouched());
    CHECK(destroy(both) && ground.bench.CountAll() == 0);
    CHECK(rig.History().UndoCount() == 1);
    CHECK(rig.rig.Undo() && rig.IsUntouched());
}

// 생성 함수가 같은 이름으로 다시 만든 컴포넌트는 같은 바닥이다. 식생은 지우지 않고 새 자리로
// 옮긴다.
TEST(FoliageEditor_PlantsFollowTheRemadeComponent) {
    GrassGround ground;
    const ObjectHandle table = ground.bench.surface.AddPlate(-100.0, 0.0, 50.0);
    ObjectHandle tableOwner;
    REQUIRE(ground.bench.Current().With<Component>(
        table, [&](const Component& value) noexcept { tableOwner = value.GetOwner(); }));
    const ObjectHandle part = ground.bench.surface.AddPlate(50.0, 6000.0, 300.0, tableOwner);
    REQUIRE(ground.bench.surface.rig.Tick());
    const usize onPart = ground.bench.PaintOnce(6000.0, 0.0);
    REQUIRE(onPart > 0);
    FollowRig rig(ground.bench, part);
    Transform place;
    REQUIRE(
        rig.Current().With<SceneComponent>(part, [&place](const SceneComponent& value) noexcept {
            place = value.WorldTransformOrComponents();
        }));
    place.translation = place.translation + Step;
    ObjectHandle again;
    {
        editor::TransactionScope scope(rig.History(), "Rebuild");
        // 다시 만드는 것은 기록하지 않지만, 그것을 부른 편집은 소유한 액터의 값을 기록한다.
        RenameOnce(rig, tableOwner);
        again = Remake(rig, part, place);
    }

    REQUIRE(!again.IsNull() && again != part);
    REQUIRE(rig.keys.Size() == ground.bench.CountAll());
    // 칸의 경계를 넘은 식생은 번호가 바뀌므로 자리로 견준다.
    const Array<Vec3d> now = FeetOf(rig.Current(), AllKeys(ground.bench));
    usize moved = 0;
    for (const Vec3d& before : rig.feet) {
        for (const Vec3d& after : now) {
            moved += (after - before - Step).Length() < Tolerance ? 1 : 0;
        }
    }

    CHECK(moved == onPart && !RowsOf(rig.Current(), again).IsEmpty());
}

// 읽기 전용 레벨, 취소한 편집, 기록 없이 지운 바닥에서는 아무것도 하지 않는다.
TEST(FoliageEditor_PlantsStayWhenTheyMust) {
    GrassGround ground;
    FollowRig rig(ground.bench, ground.plate);
    rig.canWrite = false;
    rig.ShiftOnce(rig.plate, Step);
    CHECK(rig.IsUntouched() && rig.rig.Undo() && rig.IsUntouched());
    rig.canWrite = true;
    auto begun = rig.History().Begin("Cancelled");
    REQUIRE(begun);
    rig.Shift(rig.plate, Step);
    CHECK(rig.History().Cancel(begun.Value()) && rig.IsUntouched());

    const ObjectHandle other = ground.bench.surface.AddPlate(500.0, 9000.0);
    REQUIRE(rig.Current().DestroyActor(rig.OwnerOf(rig.plate)));
    REQUIRE(ground.bench.surface.rig.Tick());
    rig.ShiftOnce(other, Step);
    CHECK(rig.IsUntouched());
}

} // namespace rocks::test::foliage_base_follower_tests_file
#endif
