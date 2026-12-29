// 범위를 옮기는 버튼들의 시험이다(Docs/Design/VirtualTexture 9.1.1절): 여러 대상의 차례와 실행
// 취소, 알리는 글, 속성 창의 버튼과 체크 상자.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/BoundsActions.h"
#include "../Private/BoundsCopyAxes.h"
#include "BoundsDetailsScene.h"

#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>

namespace rocks::editor::bounds_details_tests_file {

using namespace bounds_test;

namespace {

constexpr Vec3d BoxExtent(100.0, 50.0, 20.0);

} // namespace

// 부모와 자식 볼륨을 함께 고르면 고른 차례와 상관없이 둘 다 맞는다. 실행 취소는 하나다.
TEST(BoundsActions_ParentsFirst) {
    AssetEnv env;
    DetailsScene scene(env);
    REQUIRE(scene.ready);
    const Vec3d center(300.0, 100.0, 0.0);
    const Vec3d otherCenter(-700.0, 0.0, 50.0);
    REQUIRE(!scene.AddBox(center, BoxExtent, GroundTexture).IsNull());
    REQUIRE(!scene.AddBox(otherCenter, BoxExtent, OtherTexture).IsNull());
    const ObjectHandle parent = scene.AddVolume(Transform());
    const ObjectHandle child = scene.AddVolume(Transform(), OtherTexture);
    REQUIRE(!parent.IsNull() && !child.IsNull() && scene.Attach(child, parent));

    const usize undo = scene.History().UndoCount();
    const BoundsActionOutcome outcome = scene.Run(BoundsAction::SetVolumeBounds, {child, parent});
    CHECK(outcome.failure == ErrorCode::None && outcome.applied == 2 && outcome.refused == 0);
    CHECK(!BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome).IsValid());
    CHECK(IsNear(scene.WorldOf(parent).TransformPoint(Vec3d::Splat(0.5)), center));
    CHECK(IsNear(scene.WorldOf(child).TransformPoint(Vec3d::Splat(0.5)), otherCenter));
    CHECK(IsNear(scene.WorldOf(child).scale, BoxExtent * 2.0));
    CHECK(scene.History().UndoCount() == undo + 1);
    REQUIRE(scene.History().Undo());
    CHECK(scene.WorldOf(parent).scale == Vec3d::One());
    CHECK(scene.WorldOf(child).scale == Vec3d::One());
}

// 할 수 있는 것은 하고, 못한 것의 수와 첫 까닭을 글로 준다. 아무것도 바꾸지 않으면 실행 취소가 늘지
// 않는다.
TEST(BoundsActions_Messages) {
    AssetEnv env;
    DetailsScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(!scene.AddBox(Vec3d::Zero(), BoxExtent, GroundTexture).IsNull());
    const ObjectHandle good = scene.AddVolume(Transform());
    const ObjectHandle empty = scene.AddVolume(Transform(), AssetId{});
    REQUIRE(!good.IsNull() && !empty.IsNull());
    const usize undo = scene.History().UndoCount();

    BoundsActionOutcome outcome = scene.Run(BoundsAction::SetVolumeBounds, {empty});
    CHECK(outcome.applied == 0 && outcome.refused == 1);
    Text message = BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome);
    CHECK(Says(message, "Set Bounds changed nothing. The volume has no virtual texture."));
    CHECK(scene.History().UndoCount() == undo);

    outcome = scene.Run(BoundsAction::SetVolumeBounds, {empty, good});
    CHECK(outcome.applied == 1 && outcome.refused == 1);
    message = BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome);
    CHECK(Says(message, "did not change 1 of 2 selected components"));
    CHECK(scene.History().UndoCount() == undo + 1);

    // 알릴 것이 여럿이면 줄을 나눠 한 글로 만든다.
    outcome.coarseVolumes = 1;
    outcome.unreadMeshes = 1;
    message = BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome);
    CHECK(Says(message, "Tile Count.\n1 mesh could not be read and was left out"));
    CHECK(!Says(message, "does not cover"));
    outcome.coarseVolumes = 0;
    outcome.uncoveredVolumes = 1;
    message = BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome);
    CHECK(Says(message, "The volume does not cover all of the bounds"));
    CHECK(!Says(message, "every terrain vertex a texel"));
    outcome.unreadMeshes = 3;
    message = BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome);
    CHECK(Says(message, "3 meshes could not be read and were left out"));

    // 실패하면 앞서 바꾼 것도 되돌린다.
    REQUIRE(scene.History().Undo());
    const ObjectHandle box = scene.AddBox(Vec3d::Zero(), BoxExtent);
    outcome = scene.Run(BoundsAction::SetVolumeBounds, {good, box});
    CHECK(outcome.failure != ErrorCode::None && !outcome.isPartlyChanged);
    CHECK(Says(BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome),
               "Set Bounds failed. Nothing was changed."));
    CHECK(scene.WorldOf(good).scale == Vec3d::One());
}

// 볼륨의 Set Bounds는 가상 텍스처가 있는 것이 하나라도 있으면 눌린다.
TEST(BoundsDetails_SetBoundsButton) {
    AssetEnv env;
    DetailsScene scene(env);
    REQUIRE(scene.ready && scene.OpenInspector());
    REQUIRE(!scene.AddBox(Vec3d::Zero(), BoxExtent, GroundTexture).IsNull());
    const ObjectHandle volumes[] = {scene.AddVolume(Transform(), AssetId{}),
                                    scene.AddVolume(Transform())};
    REQUIRE(!volumes[0].IsNull() && !volumes[1].IsNull());

    REQUIRE(scene.Inspect({volumes, 1}));
    SharedPtr<ui::Element> cell = scene.ValueCell("SetBounds");
    auto* button = PartAt<ui::Button>(cell, 0);
    REQUIRE(button != nullptr);
    button->UpdateBoundAttributes();
    CHECK(!button->IsEnabled());

    REQUIRE(scene.Inspect(volumes));
    cell = scene.ValueCell("SetBounds");
    button = PartAt<ui::Button>(cell, 0);
    REQUIRE(button != nullptr);
    button->UpdateBoundAttributes();
    CHECK(button->IsEnabled());
    PressKey(*button);
    CHECK(IsNear(scene.WorldOf(volumes[1]).scale, BoxExtent * 2.0));
    CHECK(scene.WorldOf(volumes[0]).scale == Vec3d::One());
}

// 축의 필드 셋은 Copy Bounds 옆의 체크 상자로만 보인다. 체크 상자는 값을 바꾸고 실행 취소를
// 따라간다.
TEST(BoundsDetails_CopyButtons) {
    AssetEnv env;
    DetailsScene scene(env);
    REQUIRE(scene.ready && scene.OpenInspector());
    const Vec3d center(500.0, -200.0, 40.0);
    const ObjectHandle source = scene.AddBox(center, BoxExtent, {}, Yaw(20.0));
    const ObjectHandle own = scene.Add<BoxComponent>(Transform());
    const ObjectHandle copy = scene.AddCopy(own, source);
    REQUIRE(!source.IsNull() && !own.IsNull() && !copy.IsNull());
    REQUIRE(scene.Inspect({&copy, 1}));
    for (const StringView& field : BoundsCopyAxes::FieldNames) {
        CHECK(scene.FindRow(field) == 0);
    }

    const SharedPtr<ui::Element> turn = scene.ValueCell("CopyRotation");
    auto* button = PartAt<ui::Button>(turn, 0);
    REQUIRE(button != nullptr);
    PressKey(*button);
    CHECK(IsSameRotation(scene.WorldOf(own).rotation, Yaw(20.0)));

    const SharedPtr<ui::Element> cell = scene.ValueCell("CopyBounds");
    ui::CheckBox* checks[BoundsCopyAxes::AxisCount] = {};
    for (usize axis = 0; axis < BoundsCopyAxes::AxisCount; ++axis) {
        checks[axis] = PartAt<ui::CheckBox>(cell, axis);
        REQUIRE(checks[axis] != nullptr);
        checks[axis]->UpdateBoundAttributes();
        CHECK(checks[axis]->GetState() == ui::CheckState::Checked);
    }

    PressKey(*checks[2]);
    checks[2]->UpdateBoundAttributes();
    CHECK(checks[2]->GetState() == ui::CheckState::Unchecked);
    button = PartAt<ui::Button>(cell, 0);
    REQUIRE(button != nullptr);
    PressKey(*button);
    CHECK(IsNear(scene.WorldOf(own).translation, center));
    CHECK(IsNear(scene.WorldOf(own).scale, Vec3d(BoxExtent.x, BoxExtent.y, 1.0)));

    REQUIRE(scene.History().Undo() && scene.History().Undo());
    checks[2]->UpdateBoundAttributes();
    CHECK(checks[2]->GetState() == ui::CheckState::Checked);
}

} // namespace rocks::editor::bounds_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
