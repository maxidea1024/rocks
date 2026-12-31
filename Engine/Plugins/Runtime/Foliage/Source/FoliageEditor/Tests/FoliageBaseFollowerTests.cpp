// 움직이거나 지워진 바닥을 식생이 따라가는 시험이다(Docs/Design/Foliage 12.2절, 12.9절 FL4b):
// 되돌리기 하나, 부모, 어긋난 바닥, 칸과 함께 옮기기, 고른 식생, Actor 식생, 지우기, 하지 않는 때.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../FoliageTools/Tests/FoliageBaseTestSupport.h"
#include "../Private/Bases/FoliageBaseFollower.h"
#include "FoliageEditorTestSupport.h"

#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/Component.generated.h>

namespace rocks::test::foliage_base_follower_tests_file {

namespace {

using namespace rocks::test::foliage_base;
using namespace rocks::test::foliage_editor;

// 판 하나에 식생을 놓은 World와, 따라가는 편집기다.
struct FollowRig {
    FollowRig(StrokeBench& painted, ObjectHandle ground) noexcept
        : rig(painted), plate(ground),
          follower(painted.Current(), rig.History(), rig.selection,
                   Delegate<bool()>::CreateLambda([this]() noexcept { return canWrite; })) {
        REQUIRE(follower.Attach() && painted.surface.rig.Settle());
        keys = AllKeys(painted);
        before = painted.CopyAll();
        feet = FeetOf(painted.Current(), keys);
        REQUIRE(!keys.IsEmpty());
        // 경로는 모든 컴포넌트에서 같다.
        auto lease = Current().Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), StringView("relativeTransform"), path));
    }

    World& Current() noexcept {
        return rig.Current();
    }

    editor::TransactionHistory& History() noexcept {
        return rig.History();
    }

    static EditWrite WriteShift(void* user, ObjectHandle object, uint32) noexcept {
        auto& self = *static_cast<FollowRig*>(user);
        auto written = self.Current().With<SceneComponent>(
            object, [&self](SceneComponent& component) noexcept {
                Transform moved = component.RelativeTransform();
                moved.translation = moved.translation + self.shift;
                return component.SetRelativeTransform(moved);
            });
        return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                       : EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    // 열린 Transaction에서 component를 by만큼 옮긴다.
    void Shift(ObjectHandle component, const Vec3d& by) noexcept {
        shift = by;
        const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
        auto edited = EditObjects(Current().Objects(), Current().Access(),
                                  {Span<const ObjectHandle>(&component, 1),
                                   Span<const EditItem>(items), EditOrigin::User},
                                  &FollowRig::WriteShift, this);
        CHECK(edited && edited.Value().written == 1);
    }

    // 되돌리기 하나로 component를 by만큼 옮긴다.
    void ShiftOnce(ObjectHandle component, const Vec3d& by) noexcept {
        {
            editor::TransactionScope scope(History(), "Move");
            Shift(component, by);
        }

        CHECK(rig.bench.surface.rig.Tick());
    }

    // 기록 없이 옮긴다.
    void Drift(ObjectHandle component, const Vec3d& by) noexcept {
        CHECK(Current().With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            Transform moved = value.RelativeTransform();
            moved.translation = moved.translation + by;
            return value.SetRelativeTransform(moved);
        }));
        CHECK(rig.bench.surface.rig.Tick());
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        auto owner = Current().With<Component>(
            component, [](const Component& value) noexcept { return value.GetOwner(); });
        CHECK(owner);
        return owner ? owner.Value() : ObjectHandle{};
    }

    // 처음의 모든 식생이 by만큼 갔는지다. 칸을 넘은 것은 자리로 찾는다.
    bool HasMoved(const Vec3d& by) noexcept {
        const Array<FoliageInstanceKey> now = AllKeys(rig.bench);
        if (now.Size() != keys.Size()) {
            return false;
        }

        const Array<Vec3d> places = FeetOf(Current(), now);
        for (const Vec3d& foot : feet) {
            bool isFound = false;
            for (const Vec3d& place : places) {
                isFound = isFound || (place - foot - by).Length() < Tolerance;
            }

            if (!isFound) {
                return false;
            }
        }

        return true;
    }

    bool IsUntouched() noexcept {
        return IsSame(rig.bench.CopyAll(), before);
    }

    EditorRig rig;
    ObjectHandle plate;
    bool canWrite = true;
    FoliageBaseFollower follower;
    PropertyPathBuffer path;
    Vec3d shift{};
    Array<FoliageInstanceKey> keys{FoliageAllocator()};
    Array<FoliageInstance> before{FoliageAllocator()};
    Array<Vec3d> feet{FoliageAllocator()};
};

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
    rig.ShiftOnce(rig.plate, Step);
    CHECK(rig.HasMoved(Step + Vec3d(0.0, 0.0, 25.0)));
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
    const ObjectHandle part = ground.bench.surface.AddPlate(300.0, 6000.0, 300.0, tableOwner);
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
