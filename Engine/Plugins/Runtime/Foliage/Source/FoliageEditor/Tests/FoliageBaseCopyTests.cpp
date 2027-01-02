// 복제한 바닥에 식생이 복사되는 시험이다(Docs/Design/Foliage 12.7절, 12.9절 FL4d): 되돌리기 하나,
// 사본의 사본, 원본을 지우거나 옮김, 컴포넌트 복제, 액터 식생, 짝이 없는 컴포넌트, 하지 않는 때.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageFollowTestSupport.h"

#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>

namespace rocks::test::foliage_base_copy_tests_file {

namespace {

using namespace rocks::test::foliage_follow;

const Vec3d Aside(700.0, 0.0, 10.0);
const Vec3d Behind(0.0, 700.0, 20.0);

// 판에 풀을 칠해 둔 World다. plate는 이 액터의 뿌리다.
struct CopyGround {
    CopyGround() noexcept {
        plate = bench.surface.AddPlate(0.0, 0.0, 3000.0);
        World& world = bench.Current();
        ObjectHandle owner;
        REQUIRE(world.With<Component>(
            plate, [&owner](const Component& value) noexcept { owner = value.GetOwner(); }));
        REQUIRE(world.With<Actor>(
            owner, [this](Actor& value) noexcept { return value.SetRootComponent(plate); }));
        REQUIRE(bench.PaintOnce(1000.0, 1000.0) > 0);
    }

    StrokeBench bench;
    ObjectHandle plate;
};

// 열린 Transaction에서 actor를 by만큼 떨어진 곳에 복제한다.
ObjectHandle Duplicate(FollowRig& rig, ObjectHandle actor, const Vec3d& by) noexcept {
    editor::ActorDuplicateOptions options;
    options.offset = by;
    ObjectHandle copy;
    CHECK(editor::DuplicateActorsRecorded(rig.History(), rig.Current(),
                                          Span<const ObjectHandle>(&actor, 1), options,
                                          Span<ObjectHandle>(&copy, 1)));
    return copy;
}

void Delete(FollowRig& rig, ObjectHandle actor) noexcept {
    CHECK(editor::DestroyActorsRecorded(rig.History(), rig.Current(),
                                        Span<const ObjectHandle>(&actor, 1)));
}

ObjectHandle RootOf(FollowRig& rig, ObjectHandle actor) noexcept {
    ObjectHandle root;
    CHECK(rig.Current().With<Actor>(
        actor, [&root](const Actor& value) noexcept { root = value.RootComponent(); }));
    return root;
}

// 처음의 식생 하나하나가 places만큼 떨어진 곳에 하나씩 있고 그 밖에는 없는지다.
bool AreAt(FollowRig& rig, Span<const Vec3d> places) noexcept {
    CHECK(rig.rig.bench.surface.rig.Tick());
    const Array<Vec3d> now = FeetOf(rig.Current(), AllKeys(rig.rig.bench));
    for (const Vec3d& foot : rig.feet) {
        for (const Vec3d& place : places) {
            usize count = 0;
            for (const Vec3d& each : now) {
                count += (each - foot - place).Length() < Tolerance ? 1 : 0;
            }

            if (count != 1) {
                return false;
            }
        }
    }

    return now.Size() == rig.feet.Size() * places.Size();
}

} // namespace

// 바위와 식생의 사본이 되돌리기 하나로 함께 오간다. 그 뒤로 사본의 식생은 사본만 따라간다.
TEST(FoliageEditor_PlantsAreCopiedInOneUndo) {
    CopyGround ground;
    FollowRig rig(ground.bench, ground.plate);
    ObjectHandle copy;
    {
        editor::TransactionScope scope(rig.History(), "Duplicate");
        copy = Duplicate(rig, rig.OwnerOf(rig.plate), Aside);
    }

    const Vec3d both[] = {Vec3d::Zero(), Aside};
    CHECK(rig.History().UndoCount() == 1 && AreAt(rig, both));
    CHECK(rig.rig.Undo() && rig.IsUntouched());
    CHECK(rig.rig.Redo() && AreAt(rig, both));
    rig.ShiftOnce(RootOf(rig, copy), Behind);
    const Vec3d apart[] = {Vec3d::Zero(), Aside + Behind};
    CHECK(AreAt(rig, apart));
}

// 두 번 복제하고 사본도 복제한다. 그사이에 지운 사본에는 놓지 않고, 그 사본의 사본에는 놓는다.
TEST(FoliageEditor_PlantsAreCopiedToEveryCopy) {
    CopyGround ground;
    FollowRig rig(ground.bench, ground.plate);
    const ObjectHandle source = rig.OwnerOf(rig.plate);
    {
        editor::TransactionScope scope(rig.History(), "Duplicate");
        (void)Duplicate(rig, source, Aside);
        const ObjectHandle gone = Duplicate(rig, source, Behind);
        (void)Duplicate(rig, gone, Behind);
        Delete(rig, gone);
    }

    const Vec3d places[] = {Vec3d::Zero(), Aside, Behind * 2.0};
    CHECK(AreAt(rig, places) && rig.rig.Undo() && rig.IsUntouched());
}

// 같은 Transaction에서 원본을 지우거나 옮겨도 사본의 식생은 사본 위에 있다. 사본을 끌어 놓으면 놓은
// 자리에 있다.
TEST(FoliageEditor_PlantsAreCopiedWhileTheirBaseChanges) {
    CopyGround ground;
    FollowRig rig(ground.bench, ground.plate);
    const ObjectHandle source = rig.OwnerOf(rig.plate);
    {
        editor::TransactionScope scope(rig.History(), "Duplicate and Delete");
        (void)Duplicate(rig, source, Aside);
        Delete(rig, source);
    }

    const Vec3d copied[] = {Aside};
    CHECK(AreAt(rig, copied) && rig.rig.Undo() && rig.IsUntouched());
    REQUIRE(ground.bench.surface.rig.Tick());
    {
        editor::TransactionScope scope(rig.History(), "Duplicate and Move");
        const ObjectHandle copy = Duplicate(rig, source, Vec3d::Zero());
        rig.Shift(RootOf(rig, copy), Aside);
        rig.Shift(rig.plate, Behind);
    }

    const Vec3d moved[] = {Behind, Aside};
    CHECK(AreAt(rig, moved) && rig.rig.Undo() && rig.IsUntouched());
}

// 액터 안에서 컴포넌트만 복제해도 식생이 온다.
TEST(FoliageEditor_PlantsAreCopiedWithAComponent) {
    CopyGround ground;
    FollowRig rig(ground.bench, ground.plate);
    {
        editor::TransactionScope scope(rig.History(), "Duplicate Component");
        ObjectHandle copy;
        REQUIRE(editor::DuplicateComponentsRecorded(rig.History(), rig.Current(),
                                                    Span<const ObjectHandle>(&rig.plate, 1),
                                                    Span<ObjectHandle>(&copy, 1)));
        rig.Shift(copy, Aside);
    }

    const Vec3d both[] = {Vec3d::Zero(), Aside};
    CHECK(AreAt(rig, both) && rig.rig.Undo() && rig.IsUntouched());
}

// 액터 식생의 사본은 자기 액터를 받는다.
TEST(FoliageEditor_ActorPlantsAreCopied) {
    ActorBench actors;
    REQUIRE(actors.PaintOnce() == BrushCount);
    FollowRig rig(actors.bench, actors.plate);
    {
        editor::TransactionScope scope(rig.History(), "Duplicate");
        (void)Duplicate(rig, rig.OwnerOf(rig.plate), Aside);
    }

    const Vec3d both[] = {Vec3d::Zero(), Aside};
    CHECK(AreAt(rig, both) && actors.IsWhole() && actors.CountActors() == BrushCount * 2);
    CHECK(rig.rig.Undo() && rig.IsUntouched() && actors.CountActors() == BrushCount);
    CHECK(rig.rig.Redo() && AreAt(rig, both) && actors.IsWhole());
}

// 생성 함수가 만든 컴포넌트는 짝이 없다. 복제한 액터에서 이름이 같은 것이 바닥이 된다.
TEST(FoliageEditor_PlantsAreCopiedToTheSameNamedBase) {
    CopyGround ground;
    const ObjectHandle made = ground.bench.surface.AddPlate(Aside.z, Aside.x, 3000.0);
    FollowRig rig(ground.bench, ground.plate);
    const ObjectHandle source = rig.OwnerOf(rig.plate);
    const ObjectHandle copy = rig.OwnerOf(made);
    const ObjectHandle other = ground.bench.surface.AddPlate(500.0, 9000.0);
    {
        editor::TransactionScope scope(rig.History(), "Duplicate");
        rig.Shift(other, Behind);
        CHECK(rig.History().NoteCopies(Span<const ObjectHandle>(&source, 1),
                                       Span<const ObjectHandle>(&copy, 1)));
    }

    const Vec3d both[] = {Vec3d::Zero(), Aside};
    CHECK(AreAt(rig, both));
}

// 읽기 전용이거나 기록하지 않으면 복사하지 않는다. 칸 자신은 복제하지 못한다.
TEST(FoliageEditor_PlantsAreNotCopiedWhenTheyMustNot) {
    CopyGround ground;
    FollowRig rig(ground.bench, ground.plate);
    const ObjectHandle source = rig.OwnerOf(rig.plate);
    rig.canWrite = false;
    {
        editor::TransactionScope scope(rig.History(), "Duplicate");
        (void)Duplicate(rig, source, Aside);
    }

    CHECK(rig.IsUntouched());
    rig.canWrite = true;
    (void)Duplicate(rig, source, Behind);
    CHECK(rig.IsUntouched());
    auto refusal = editor::CheckActorDuplicate(rig.Current(), rig.OwnerOf(rig.keys[0].cell));
    CHECK(refusal && refusal.Value() == editor::ActorDuplicateRefusal::ClassRefuses);
}

} // namespace rocks::test::foliage_base_copy_tests_file
#endif
