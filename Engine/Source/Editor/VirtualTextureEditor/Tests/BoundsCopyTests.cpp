// 다른 Actor의 회전과 범위를 옮기는 시험이다(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/BoundsCopy.h"
#include "../Private/BoundsCopyAxes.h"
#include "BoundsTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <EditorBackend/Transactions/TransactionScope.h>

namespace rocks::editor::bounds_copy_tests_file {

using namespace bounds_test;

namespace {

constexpr Vec3d SourceExtent(100.0, 50.0, 20.0);
constexpr Vec3d SourceCenter(500.0, -200.0, 40.0);

struct CopyScene : BoundsScene {
    using BoundsScene::BoundsScene;

    BoundsCopyProblem Copy(ObjectHandle component) noexcept {
        TransactionScope scope(History(), "Copy Bounds");
        auto copied = BoundsCopy::CopyBounds(GetWorld(), setup.Packages(), component);
        CHECK(scope.IsOpen() && copied);
        return copied ? copied.Value().problem : BoundsCopyProblem::None;
    }

    BoundsCopyProblem Turn(ObjectHandle component) noexcept {
        TransactionScope scope(History(), "Copy Rotation");
        auto copied = BoundsCopy::CopyRotation(GetWorld(), component);
        CHECK(scope.IsOpen() && copied);
        return copied ? copied.Value().problem : BoundsCopyProblem::None;
    }

    template <typename Edit>
    void Change(ObjectHandle component, Edit&& edit) noexcept {
        CHECK(GetWorld().With<BoundsCopyComponent>(
            component, [&](BoundsCopyComponent& value) noexcept { edit(value); }));
    }
};

} // namespace

// Copy Rotation은 회전만 옮긴다. 붙은 Actor도 월드 회전이 같아진다.
TEST(BoundsCopy_RotationOnly) {
    AssetEnv env;
    CopyScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle source = scene.AddBox(SourceCenter, SourceExtent, {}, Yaw(35.0));
    const Vec3d location(10.0, 20.0, 30.0);
    const Vec3d scale(2.0, 3.0, 4.0);
    const ObjectHandle own = scene.Add<BoxComponent>(Transform(Quatd::Identity(), location, scale));
    const ObjectHandle copy = scene.AddCopy(own, source);
    REQUIRE(!source.IsNull() && !own.IsNull() && !copy.IsNull());

    const usize undo = scene.History().UndoCount();
    CHECK(scene.Turn(copy) == BoundsCopyProblem::None);
    CHECK(IsSameRotation(scene.WorldOf(own).rotation, Yaw(35.0)));
    CHECK(IsNear(scene.WorldOf(own).translation, location));
    CHECK(IsNear(scene.WorldOf(own).scale, scale));
    CHECK(scene.History().UndoCount() == undo + 1);
    REQUIRE(scene.History().Undo());
    CHECK(IsSameRotation(scene.WorldOf(own).rotation, Quatd::Identity()));

    const ObjectHandle parent =
        scene.Add<BoxComponent>(Transform(Yaw(-50.0), Vec3d(5.0, 5.0, 5.0), Vec3d::One()));
    REQUIRE(!parent.IsNull() && scene.Attach(own, parent));
    const Vec3d attached = scene.WorldOf(own).translation;
    CHECK(scene.Turn(copy) == BoundsCopyProblem::None);
    CHECK(IsSameRotation(scene.WorldOf(own).rotation, Yaw(35.0)));
    CHECK(IsNear(scene.WorldOf(own).translation, attached));
}

// Copy Bounds는 자기 회전을 지키고, 한 변이 2인 상자가 가져온 범위를 덮게 한다. 끈 축은 배율을
// 지킨다.
TEST(BoundsCopy_BoundsOfTwoUnitCube) {
    AssetEnv env;
    CopyScene scene(env);
    REQUIRE(scene.ready);
    const Quatd turned = Yaw(35.0);
    const ObjectHandle source = scene.AddBox(SourceCenter, SourceExtent, {}, turned);
    const ObjectHandle own =
        scene.Add<BoxComponent>(Transform(turned, Vec3d::Zero(), Vec3d(7.0, 8.0, 9.0)));
    const ObjectHandle copy = scene.AddCopy(own, source);
    REQUIRE(!source.IsNull() && !own.IsNull() && !copy.IsNull());
    scene.Change(copy, [](BoundsCopyComponent& value) noexcept { value.copyYBounds = false; });

    CHECK(scene.Copy(copy) == BoundsCopyProblem::None);
    CHECK(IsSameRotation(scene.WorldOf(own).rotation, turned));
    CHECK(IsNear(scene.WorldOf(own).translation, SourceCenter));
    CHECK(IsNear(scene.WorldOf(own).scale, Vec3d(SourceExtent.x, 8.0, SourceExtent.z)));

    scene.Change(copy, [](BoundsCopyComponent& value) noexcept { value.copyYBounds = true; });
    CHECK(scene.Copy(copy) == BoundsCopyProblem::None);
    CHECK(IsNear(scene.WorldOf(own).scale, SourceExtent));
}

// keepOwnBoundsScale이면 자기 범위가 가져온 범위와 같아진다. 원점이 가장 작은 구석인 볼륨도 맞는다.
// 평평한 범위는 그 축의 반 크기를 0.5 cm로 한다.
TEST(BoundsCopy_KeepsOwnBounds) {
    AssetEnv env;
    CopyScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle source = scene.AddBox(SourceCenter, SourceExtent);
    const ObjectHandle flat = scene.AddBox(SourceCenter, Vec3d(100.0, 50.0, 0.0));
    const ObjectHandle volume = scene.AddVolume(
        Transform(Quatd::Identity(), Vec3d(1.0, 2.0, 3.0), Vec3d(5.0, 6.0, 7.0)), AssetId{});
    const ObjectHandle copy = scene.AddCopy(volume, source);
    const ObjectHandle flatCopy = scene.AddCopy(volume, flat);
    REQUIRE(!source.IsNull() && !flat.IsNull() && !volume.IsNull() && !copy.IsNull() &&
            !flatCopy.IsNull());
    for (const ObjectHandle component : {copy, flatCopy}) {
        scene.Change(component,
                     [](BoundsCopyComponent& value) noexcept { value.keepOwnBoundsScale = true; });
    }

    CHECK(scene.Copy(copy) == BoundsCopyProblem::None);
    CHECK(IsNear(scene.WorldOf(volume).translation, SourceCenter - SourceExtent));
    CHECK(IsNear(scene.WorldOf(volume).scale, SourceExtent * 2.0));

    CHECK(scene.Copy(flatCopy) == BoundsCopyProblem::None);
    CHECK(IsNear(scene.WorldOf(volume).translation, SourceCenter - Vec3d(100.0, 50.0, 0.5)));
    CHECK(IsNear(scene.WorldOf(volume).scale, Vec3d(200.0, 100.0, 1.0)));
}

// 여러 축으로 돌리면 평평한 물체의 두께가 반올림 때문에 꼭 0이 아니다. 그래도 평평한 것으로 친다.
TEST(BoundsCopy_FlatWhenTurned) {
    const Quatd turned = Rotator<double>(10.0, 35.0, 0.0).ToQuaternion();
    AssetEnv env;
    CopyScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle flat = scene.AddBox(SourceCenter, Vec3d(25000.0, 25000.0, 0.0), {}, turned);
    const ObjectHandle own =
        scene.Add<BoxComponent>(Transform(turned, Vec3d::Zero(), Vec3d(7.0, 8.0, 9.0)));
    const ObjectHandle fromFlat = scene.AddCopy(own, flat);
    REQUIRE(!flat.IsNull() && !own.IsNull() && !fromFlat.IsNull());
    CHECK(scene.Copy(fromFlat) == BoundsCopyProblem::None);
    CHECK(IsNear(scene.WorldOf(own).scale, Vec3d(25000.0, 25000.0, 0.5)));

    // 자기 크기가 없는 축은 배율을 지킨다.
    const Vec3d scale(2.0, 3.0, 4.0);
    const ObjectHandle source = scene.AddBox(SourceCenter, SourceExtent, {}, turned);
    const ObjectHandle plane = scene.AddBox(Vec3d(3.0, 5.0, 7.0), Vec3d(100.0, 50.0, 0.0));
    REQUIRE(!source.IsNull() && !plane.IsNull());
    REQUIRE(scene.Place(plane, Transform(turned, Vec3d(3.0, 5.0, 7.0), scale)));
    const ObjectHandle fromSource = scene.AddCopy(plane, source);
    REQUIRE(!fromSource.IsNull());
    scene.Change(fromSource,
                 [](BoundsCopyComponent& value) noexcept { value.keepOwnBoundsScale = true; });
    CHECK(scene.Copy(fromSource) == BoundsCopyProblem::None);
    CHECK(IsNear(scene.WorldOf(plane).scale, Vec3d(1.0, 1.0, scale.z)));
    CHECK(IsNear(scene.WorldOf(plane).translation, SourceCenter));
}

// 옮길 수 없으면 까닭을 주고 아무것도 바꾸지 않는다.
TEST(BoundsCopy_Problems) {
    AssetEnv env;
    CopyScene scene(env);
    REQUIRE(scene.ready);
    const Vec3d location(1.0, 2.0, 3.0);
    const Transform before(Quatd::Identity(), location, Vec3d::One());
    const ObjectHandle own = scene.AddBox(location, SourceExtent);
    const ObjectHandle empty = scene.Add<SceneComponent>(before);
    const ObjectHandle source = scene.AddBox(SourceCenter, SourceExtent);
    const ObjectHandle unset = scene.AddCopy(own, {});
    const ObjectHandle fromEmpty = scene.AddCopy(own, empty);
    const ObjectHandle fromSource = scene.AddCopy(own, source);
    const ObjectHandle emptyOwn = scene.AddCopy(empty, source);
    REQUIRE(!own.IsNull() && !empty.IsNull() && !source.IsNull() && !unset.IsNull() &&
            !fromEmpty.IsNull() && !fromSource.IsNull() && !emptyOwn.IsNull());
    CHECK(scene.Turn(unset) == BoundsCopyProblem::NoSource);
    CHECK(scene.Copy(unset) == BoundsCopyProblem::NoSource);
    CHECK(scene.Copy(fromEmpty) == BoundsCopyProblem::NothingToCopy);
    // 충돌을 끈 물체는 useColliding...이 세지 않는다.
    scene.Change(fromSource, [](BoundsCopyComponent& value) noexcept {
        value.useCollidingComponentsForSourceBounds = true;
    });
    CHECK(scene.GetWorld().With<BoxComponent>(source, [](BoxComponent& box) noexcept {
        return box.SetCollisionEnabled(CollisionEnabled::NoCollision);
    }));
    CHECK(scene.Copy(fromSource) == BoundsCopyProblem::NothingToCopy);
    scene.Change(emptyOwn,
                 [](BoundsCopyComponent& value) noexcept { value.keepOwnBoundsScale = true; });
    CHECK(scene.Copy(emptyOwn) == BoundsCopyProblem::NoOwnBounds);
    CHECK(scene.WorldOf(own).translation == location && scene.WorldOf(own).scale == Vec3d::One());

    {
        auto unrecorded = scene.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.GetWorld().DestroyActor(scene.GetWorld().GetOwningActor(source)));
        REQUIRE(scene.GetWorld().Settle());
    }

    CHECK(scene.Turn(fromSource) == BoundsCopyProblem::SourceMissing);
    CHECK(!BoundsCopy::CopyRotation(scene.GetWorld(), own));
}

// 축은 여러 component에서 함께 읽고 쓴다. 값이 다르면 미정이고, 쓰기는 실행 취소 하나다.
TEST(BoundsCopy_Axes) {
    AssetEnv env;
    CopyScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle own = scene.AddBox(Vec3d::Zero(), SourceExtent);
    const ObjectHandle copies[] = {scene.AddCopy(own, {}), scene.AddCopy(own, {})};
    REQUIRE(!copies[0].IsNull() && !copies[1].IsNull());
    World& world = scene.GetWorld();
    for (usize axis = 0; axis < BoundsCopyAxes::AxisCount; ++axis) {
        CHECK(BoundsCopyAxes::Read(world, copies, axis) == ui::CheckState::Checked);
        REQUIRE(BoundsCopyAxes::Write(world, scene.History(), {copies, 1}, axis, false));
        CHECK(BoundsCopyAxes::Read(world, copies, axis) == ui::CheckState::Indeterminate);
        const usize undo = scene.History().UndoCount();
        REQUIRE(BoundsCopyAxes::Write(world, scene.History(), copies, axis, false));
        CHECK(BoundsCopyAxes::Read(world, copies, axis) == ui::CheckState::Unchecked);
        CHECK(scene.History().UndoCount() == undo + 1);
        REQUIRE(scene.History().Undo());
        CHECK(BoundsCopyAxes::Read(world, copies, axis) == ui::CheckState::Indeterminate);
    }
}

} // namespace rocks::editor::bounds_copy_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
