#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonBoneDetailsPanel.h"
#include "../Private/Skeleton/SkeletonBonePose.h"
#include "../Private/Skeleton/SkeletonDetailsPanel.h"
#include "../Private/Skeleton/SkeletonDetailsTab.h"
#include "BonePoseTestSupport.h"
#include "SkeletonSocketEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Overlay.h>

// 고른 본의 Details 시험이다(Docs/Design/MeshEditor 17.13절 3·4): 고른 것에 따른 행, 보일 묶음,
// local과 world, 값 고치기와 끌기, 되돌리기, 복사와 붙이기, 늦게 온 확정.
namespace skeleton_bone_details_tests_file {

using namespace skeleton_socket_edit_test;
using bone_pose_test::BoneSpec;
using bone_pose_test::PosedPreview;
using editor::SkeletonBoneDetailsPanel;
using editor::SkeletonBonePose;
using editor::SkeletonBoneRow;
using editor::SkeletonBoneRows;
using editor::SkeletonBoneTransform;
using ui::TransformRow;

namespace {

constexpr Vec2 DetailsWindow{600, 900};
constexpr double Tolerance = 2.0e-3;
constexpr SkeletonBoneTransform Posed = SkeletonBoneTransform::Bone;
constexpr SkeletonBoneTransform Reference = SkeletonBoneTransform::Reference;

// EditBench의 스켈레톤에 시험이 정한 자세를 보이는 시험대다. root는 (10, 0, 0)에서 Yaw로 90°
// 돌았고, spine은 root의 X로 20, hand는 spine의 X로 5 떨어져 있다. 그래서 spine의 메시 공간
// 자리는 (10, 20, 0)이다. spine의 기준 자세는 X로 15다.
struct BoneDetailsBench : EditBench {
    BoneDetailsBench() noexcept : app(assets.scene.allocator) {
        Scene& scene = assets.scene;
        Allocator& allocator = scene.allocator;
        app.SetClock(clock.Function());
        const bool started = ready;
        ready = false;
        auto madePreview = SharedPtr<PosedPreview>::TryMake(allocator, allocator);
        auto madePose = SharedPtr<SkeletonBonePose>::TryMake(allocator, allocator);
        auto madePanel = SharedPtr<SkeletonBoneDetailsPanel>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!started || !madePreview || !madePose || !madePanel || !root) {
            return;
        }

        preview = Move(madePreview.Value());
        pose = Move(madePose.Value());
        panel = Move(madePanel.Value());
        ready = FillBones() && pose->Start({.document = scene.bodyDoc, .window = &window}).IsOk() &&
                panel
                    ->Initialize({.state = state,
                                  .pose = pose,
                                  .source = preview,
                                  .shaper = scene.shaper,
                                  .platform = Clipboard()})
                    .IsOk() &&
                root.Value()->TryAddChild(panel).IsOk();
        if (ready) {
            app.SetRoot(root.Value());
            Frames();
        }
    }

    ~BoneDetailsBench() noexcept {
        if (panel) {
            panel->Disconnect();
        }

        app.SetRoot({});
        app.Shutdown();
        panel.Reset();
        if (pose) {
            pose->Release();
        }
    }

    static ui::Platform Clipboard() noexcept {
        return {.readClipboardText = &ReadTestClipboard, .writeClipboardText = &WriteTestClipboard};
    }

    static Transform At(double x, double yaw = 0.0) noexcept {
        return Transform(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), Vec3d(x, 0.0, 0.0),
                         Vec3d::One());
    }

    bool FillBones() noexcept {
        Scene& scene = assets.scene;
        const BoneSpec bones[] = {
            {.name = scene.Intern("root"), .local = At(10.0, 90.0)},
            {.name = scene.Intern("spine"),
             .parent = 0,
             .local = At(20.0),
             .reference = Optional<Transform>(At(15.0))},
            {.name = scene.Intern("hand"), .parent = 1, .local = At(5.0)},
            {.name = scene.Intern("VB hand"), .parent = 1, .local = At(5.0), .isVirtual = true}};
        return preview->bones.TryAppend(bones).IsOk();
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 3; ++frame) {
            // 미리보기는 한 프레임 늦게 따른다.
            CHECK(preview->Apply(pose->Offsets()));
            panel->ShowPose();
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(DetailsWindow, {}), SectionTestDpi));
        }
    }

    SkeletonBoneRows& Rows() noexcept {
        return *panel->Rows();
    }

    bool Show(Span<const SkeletonItemRef> items) noexcept {
        const bool picked = Pick(items);
        Frames();
        return picked;
    }

    bool Show(StringView bone) noexcept {
        const SkeletonItemRef one = Ref(SkeletonItemKind::Bone, bone);
        return Show(Span<const SkeletonItemRef>(&one, 1));
    }

    ui::PropertyGridItem Describe(SkeletonBoneRow row) noexcept {
        ui::PropertyGridItem item;
        CHECK(Rows().Describe(SkeletonBoneRows::KeyOf(row), item));
        return item;
    }

    ui::NumericEntryBox& Entry(TransformRow row, uint32 component) noexcept {
        ui::TransformRowValue& box = *Rows().ValueBox(Posed, row);
        return *(row == TransformRow::Rotation ? box.Rotator()->Vector() : box.Vector())
                    ->Entry(component);
    }

    // 칸 셋이 values를 보이는지다.
    bool Shows(SkeletonBoneTransform transform, TransformRow row, double x, double y,
               double z) noexcept {
        const auto box = Rows().ValueBox(transform, row);
        const double values[] = {x, y, z};
        bool same = static_cast<bool>(box);
        for (uint32 index = 0; same && index < 3; ++index) {
            const Optional<double> shown = box->GetComponent(index);
            same = shown.HasValue() && math::Abs(shown.Value() - values[index]) <= Tolerance;
        }

        return same;
    }

    bool IsBlank(SkeletonBoneTransform transform, TransformRow row, uint32 component) noexcept {
        const auto box = Rows().ValueBox(transform, row);
        return box && !box->GetComponent(component).HasValue();
    }

    Vec3d Moved(StringView bone) noexcept {
        return pose->Find(assets.scene.Intern(bone)).translation;
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    void Click(const ui::Element& element, input::Key held = input::Key::None) noexcept {
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(held)));
        }

        const Vec2 at = CenterOf(element);
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(app.RoutePointer(
                {.type = type, .position = at, .button = input::MouseButton::Left}));
        }

        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(held)));
        }

        Frames();
    }

    void Send(ui::PointerEventType type, Vec2 delta = {}) noexcept {
        ui::PointerEvent event{
            .type = type, .position = grabbed, .button = input::MouseButton::Left};
        event.delta = delta;
        event.hasDelta = delta != Vec2{};
        CHECK(app.RoutePointer(event));
    }

    // spin의 끌기를 시작한다. 값은 아직 그대로다.
    bool Grab(const ui::SpinBox& spin) noexcept {
        grabbed = CenterOf(spin);
        Send(ui::PointerEventType::Down);
        grabbed.x += 20.0f;
        Send(ui::PointerEventType::Move);
        return spin.IsDragging();
    }

    void Pull(float pixels) noexcept {
        Send(ui::PointerEventType::Move, Vec2{pixels, 0.0f});
    }

    void Drop() noexcept {
        Send(ui::PointerEventType::Up);
        Frames();
    }

    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<PosedPreview> preview;
    SharedPtr<SkeletonBonePose> pose;
    SharedPtr<SkeletonBoneDetailsPanel> panel;
    Vec2 grabbed{};
};

} // namespace

// 본이나 가상 본을 고르면 그 행이고, 소켓이 하나라도 있으면 비운다. 가상 본은 값만 보인다.
TEST(SkeletonBoneDetails_FollowsSelection) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Rows().RootCount() == 0u);
    REQUIRE(bench.Show("spine"));
    ui::PropertyGridItem item;
    REQUIRE(bench.Rows().RootCount() == 2u);
    CHECK(bench.Rows().Describe(bench.Rows().RootKey(0), item) &&
          ShowsAs(item.displayName.text, "Bone"));
    CHECK(bench.Rows().Describe(bench.Rows().RootKey(1), item) &&
          ShowsAs(item.displayName.text, "Transforms") &&
          bench.Rows().ChildCount(bench.Rows().RootKey(1)) == 3u);
    ui::EditableText& name = bench.Rows().NameBox()->Editor();
    CHECK(name.GetText() == "spine" && name.IsReadOnly());
    CHECK(bench.Shows(Posed, TransformRow::Location, 20.0, 0.0, 0.0) &&
          bench.Shows(Posed, TransformRow::Scale, 1.0, 1.0, 1.0) &&
          bench.Shows(Reference, TransformRow::Location, 15.0, 0.0, 0.0));
    CHECK(bench.Describe(SkeletonBoneRow::BoneLocation).enabled &&
          !bench.Describe(SkeletonBoneRow::BoneLocation).differsFromDefault &&
          bench.Describe(SkeletonBoneRow::ReferenceLocation).readOnly);

    const SkeletonItemRef onlyVirtual[] = {bench.Ref(SkeletonItemKind::VirtualBone, "VB hand")};
    REQUIRE(bench.Show(onlyVirtual));
    CHECK(bench.Rows().NameBox()->Editor().GetText() == "VB hand" &&
          bench.Shows(Posed, TransformRow::Location, 5.0, 0.0, 0.0) &&
          !bench.Describe(SkeletonBoneRow::BoneLocation).enabled);

    const SkeletonItemRef mixed[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                     bench.Ref(OnMesh, "Grip")};
    REQUIRE(bench.Show(mixed));
    CHECK(bench.Rows().RootCount() == 0u && !bench.Rows().NameBox());
}

// 여럿이면 같은 값은 그 값, 다른 값은 빈 칸이고 끌 수 없다. 친 값은 부모와 자식 모두 그 값이 된다.
TEST(SkeletonBoneDetails_Many) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready);
    const SkeletonItemRef two[] = {bench.Ref(SkeletonItemKind::Bone, "hand"),
                                   bench.Ref(SkeletonItemKind::Bone, "spine")};
    REQUIRE(bench.Show(two));
    const ui::EditableText& name = bench.Rows().NameBox()->Editor();
    CHECK(name.GetText().IsEmpty() && ShowsAs(name.HintText(), "Multiple Values"));
    CHECK(bench.IsBlank(Posed, TransformRow::Location, 0) &&
          !bench.IsBlank(Posed, TransformRow::Location, 1) &&
          bench.IsBlank(Reference, TransformRow::Location, 0) &&
          bench.Describe(SkeletonBoneRow::BoneLocation).undetermined &&
          bench.Entry(TransformRow::Location, 1).Spin() == nullptr);

    REQUIRE(TypeNumber(bench.Entry(TransformRow::Location, 0), "42"));
    CHECK(bench.Recorded("Set Location") &&
          bench.Shows(Posed, TransformRow::Location, 42.0, 0.0, 0.0));
    CHECK(bench.Moved("spine").Equals(Vec3d(22.0, 0.0, 0.0), Tolerance) &&
          bench.Moved("hand").Equals(Vec3d(37.0, 0.0, 0.0), Tolerance));

    // 메시 공간에서도 자식이 부모만큼 더 움직이지 않는다.
    REQUIRE(bench.Undo());
    bench.Click(*bench.Rows().SpaceButton(TransformRow::Location));
    REQUIRE(TypeNumber(bench.Entry(TransformRow::Location, 1), "100"));
    CHECK(bench.Recorded("Set Location") &&
          bench.Shows(Posed, TransformRow::Location, 10.0, 100.0, 0.0));
    CHECK(bench.Moved("spine").Equals(Vec3d(80.0, 0.0, 0.0), Tolerance) &&
          bench.Moved("hand").Equals(Vec3d(-5.0, 0.0, 0.0), Tolerance));

    // 가상 본이 섞여 있어도 본은 고친다.
    REQUIRE(bench.Undo());
    const SkeletonItemRef withVirtual[] = {two[1],
                                           bench.Ref(SkeletonItemKind::VirtualBone, "VB hand")};
    REQUIRE(bench.Show(withVirtual));
    CHECK(bench.Describe(SkeletonBoneRow::BoneLocation).enabled);
    REQUIRE(TypeNumber(bench.Entry(TransformRow::Location, 2), "3"));
    CHECK(bench.Recorded("Set Location") && bench.pose->Offsets().Size() == 1u);
}

// 여럿이 함께 보이는 값은 본마다 조금 다를 수 있다. 고치지 않고 떠난 칸과 같은 값의 확정은 기록이
// 없고, 다른 값은 쓴다.
TEST(SkeletonBoneDetails_ManyUntouched) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready);
    bench.preview->bones[1].local.translation.y = 7.0;
    bench.preview->bones[2].local.translation.y = 7.00005;
    const SkeletonItemRef two[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                   bench.Ref(SkeletonItemKind::Bone, "hand")};
    REQUIRE(bench.Show(two) && !bench.IsBlank(Posed, TransformRow::Location, 1));
    REQUIRE(TypeNumber(bench.Entry(TransformRow::Location, 1), "7"));
    CHECK(bench.Unchanged() && bench.pose->Offsets().IsEmpty());
    REQUIRE(TypeNumber(bench.Entry(TransformRow::Location, 1), "8"));
    CHECK(bench.Recorded("Set Location") && bench.pose->Offsets().Size() == 2u &&
          bench.Shows(Posed, TransformRow::Scale, 1.0, 1.0, 1.0) &&
          !bench.IsBlank(Posed, TransformRow::Location, 1));
}

// 보일 묶음은 고른 것이 바뀌어도 남는다. 꺼진 묶음의 행은 없다.
TEST(SkeletonBoneDetails_ShownTransforms) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("spine"));
    const uint64 transforms = bench.Rows().RootKey(1);
    CHECK(bench.Rows().ChildKey(transforms, 1) == SkeletonBoneRows::KeyOf(SkeletonBoneRow::Bone) &&
          bench.Rows().ChildKey(transforms, 2) ==
              SkeletonBoneRows::KeyOf(SkeletonBoneRow::Reference));
    bench.Click(*bench.Rows().ShownBox()->Segment(1));
    CHECK(!bench.Rows().IsShown(Posed) && bench.Rows().IsShown(Reference) &&
          bench.Rows().ChildCount(transforms) == 2u &&
          bench.Rows().ChildKey(transforms, 1) ==
              SkeletonBoneRows::KeyOf(SkeletonBoneRow::Reference));
    CHECK(!bench.Rows().ValueBox(Posed, TransformRow::Location) &&
          bench.Shows(Reference, TransformRow::Location, 15.0, 0.0, 0.0));

    REQUIRE(bench.Show("hand"));
    CHECK(!bench.Rows().IsShown(Posed) && bench.Rows().ShownBox()->Values().Size() == 1u);
    bench.Click(*bench.Rows().ShownBox()->Segment(0), input::Key::LeftControl);
    CHECK(bench.Rows().IsShown(Posed) && bench.Rows().IsShown(Reference) &&
          bench.Shows(Posed, TransformRow::Location, 5.0, 0.0, 0.0));
}

// 단추는 그 행만, Shift와 함께면 셋 모두 메시 공간으로 바꾼다. 값은 쓰지 않는다.
TEST(SkeletonBoneDetails_Space) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("spine"));
    bench.Click(*bench.Rows().SpaceButton(TransformRow::Location));
    CHECK(bench.Rows().IsWorld(TransformRow::Location) &&
          !bench.Rows().IsWorld(TransformRow::Rotation) &&
          bench.Shows(Posed, TransformRow::Location, 10.0, 20.0, 0.0) &&
          bench.Shows(Posed, TransformRow::Rotation, 0.0, 0.0, 0.0));
    bench.Click(*bench.Rows().SpaceButton(TransformRow::Rotation), input::Key::LeftShift);
    for (const TransformRow row :
         {TransformRow::Location, TransformRow::Rotation, TransformRow::Scale}) {
        CHECK(bench.Rows().IsWorld(row));
    }

    CHECK(bench.Shows(Posed, TransformRow::Rotation, 0.0, 0.0, 90.0) && bench.Unchanged() &&
          bench.Shows(Reference, TransformRow::Location, 15.0, 0.0, 0.0));
    REQUIRE(TypeNumber(bench.Entry(TransformRow::Rotation, ui::RotatorYawComponent), "30"));
    CHECK(bench.Recorded("Set Rotation") &&
          bench.Shows(Posed, TransformRow::Rotation, 0.0, 0.0, 30.0) &&
          bench.Shows(Posed, TransformRow::Location, 10.0, 20.0, 0.0));
    bench.Click(*bench.Rows().SpaceButton(TransformRow::Scale), input::Key::LeftShift);
    CHECK(!bench.Rows().IsWorld(TransformRow::Location) &&
          bench.Shows(Posed, TransformRow::Rotation, 0.0, 0.0, -60.0));
}

// 끄는 동안에는 미리 보기만 바뀌고 놓을 때 기록 하나를 남긴다. Esc는 끌기 전으로 되돌린다.
TEST(SkeletonBoneDetails_Drag) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("spine"));
    ui::SpinBox* const spin = bench.Entry(TransformRow::Location, 0).Spin();
    REQUIRE(spin != nullptr && bench.Grab(*spin));
    CHECK(bench.Rows().IsDragging() && !bench.pose->IsPreviewing());
    bench.Pull(40.0f);
    const double pulled = spin->Value();
    REQUIRE(bench.pose->IsPreviewing() && pulled != 20.0);
    CHECK(math::Abs(bench.Moved("spine").x - (pulled - 20.0)) <= Tolerance && bench.Unchanged());
    // 미리보기가 따라온 뒤에도 끌기 전 자세에서 잰다.
    bench.Frames();
    bench.Pull(40.0f);
    CHECK(spin->Value() != pulled &&
          math::Abs(bench.Moved("spine").x - (spin->Value() - 20.0)) <= Tolerance);
    bench.Drop();
    CHECK(bench.Recorded("Set Location") && !bench.pose->IsPreviewing() &&
          !bench.Rows().IsDragging() &&
          bench.Shows(Posed, TransformRow::Location, spin->Value(), 0.0, 0.0));

    ui::SpinBox* const yaw = bench.Entry(TransformRow::Rotation, ui::RotatorYawComponent).Spin();
    REQUIRE(yaw != nullptr && bench.Grab(*yaw));
    bench.Pull(40.0f);
    REQUIRE(bench.pose->IsPreviewing());
    CHECK(bench.app.SetFocus(SectionTestUser, *yaw));
    CHECK(bench.app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Escape)));
    bench.Drop();
    CHECK(bench.Unchanged() && !bench.pose->IsPreviewing() && yaw->Value() == 0.0);
}

// 끄는 중에 실행 취소가 적용되거나 다른 본을 고르면 끄던 값은 버려진다.
TEST(SkeletonBoneDetails_DragInterrupted) {
    {
        // 잡기만 하고 움직이지 않은 때다.
        BoneDetailsBench bench;
        REQUIRE(bench.ready && bench.Show("spine") &&
                TypeNumber(bench.Entry(TransformRow::Location, 0), "30") &&
                bench.Recorded("Set Location"));
        bench.Frames();
        ui::SpinBox* const spin = bench.Entry(TransformRow::Location, 0).Spin();
        REQUIRE(spin != nullptr && bench.Grab(*spin) && bench.Rows().IsDragging() &&
                !bench.pose->IsPreviewing());
        REQUIRE(bench.Undo());
        CHECK(!bench.Rows().IsDragging());
        bench.Pull(40.0f);
        bench.Drop();
        CHECK(bench.Unchanged() && bench.Moved("spine") == Vec3d() &&
              bench.Shows(Posed, TransformRow::Location, 20.0, 0.0, 0.0));
    }

    for (const bool reselects : {false, true}) {
        BoneDetailsBench bench;
        REQUIRE(bench.ready && bench.Show("spine") &&
                TypeNumber(bench.Entry(TransformRow::Location, 0), "30") &&
                bench.Recorded("Set Location"));
        bench.Frames();
        ui::SpinBox* const spin = bench.Entry(TransformRow::Location, 0).Spin();
        REQUIRE(spin != nullptr && bench.Grab(*spin));
        bench.Pull(40.0f);
        REQUIRE(bench.pose->IsPreviewing());
        REQUIRE(reselects ? bench.Pick(SkeletonItemKind::Bone, "hand") : bench.Undo());
        CHECK(!bench.pose->IsPreviewing() && !bench.Rows().IsDragging());
        const double kept = reselects ? 10.0 : 0.0;
        if (!reselects) {
            bench.Pull(40.0f);
        }

        bench.Send(ui::PointerEventType::Up);
        bench.Frames();
        CHECK(bench.Unchanged() && !bench.pose->IsPreviewing() &&
              math::Abs(bench.Moved("spine").x - kept) <= Tolerance &&
              bench.Moved("hand") == Vec3d());
        CHECK(bench.Shows(Posed, TransformRow::Location, reselects ? 5.0 : 20.0, 0.0, 0.0));
    }
}

// 되돌리기 화살표는 더한 자세가 있는 행과 그 묶음에 있다. 화살표는 그 행만, 묶음은 모두 되돌린다.
TEST(SkeletonBoneDetails_Reset) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("spine") &&
            TypeNumber(bench.Entry(TransformRow::Location, 0), "30") &&
            TypeNumber(bench.Entry(TransformRow::Scale, 1), "2"));
    bench.records = bench.UndoCount();
    CHECK(bench.Describe(SkeletonBoneRow::Bone).differsFromDefault &&
          bench.Describe(SkeletonBoneRow::BoneLocation).differsFromDefault &&
          !bench.Describe(SkeletonBoneRow::BoneRotation).differsFromDefault &&
          bench.Describe(SkeletonBoneRow::BoneScale).differsFromDefault &&
          !bench.Describe(SkeletonBoneRow::Reference).differsFromDefault);
    bench.Rows().OnResetToDefault(SkeletonBoneRows::KeyOf(SkeletonBoneRow::BoneLocation));
    CHECK(bench.Recorded("Reset to Default") &&
          bench.Shows(Posed, TransformRow::Location, 20.0, 0.0, 0.0) &&
          bench.Shows(Posed, TransformRow::Scale, 1.0, 2.0, 1.0));
    REQUIRE(bench.Undo());
    bench.Rows().OnResetToDefault(SkeletonBoneRows::KeyOf(SkeletonBoneRow::Bone));
    CHECK(bench.Recorded("Reset to Default") && bench.pose->Offsets().IsEmpty() &&
          !bench.Describe(SkeletonBoneRow::Bone).differsFromDefault);
    bench.Rows().OnResetToDefault(SkeletonBoneRows::KeyOf(SkeletonBoneRow::Reference));
    CHECK(bench.Unchanged());
}

// 행과 묶음을 복사해 다른 본에 붙인다. 맞지 않는 글은 아무것도 바꾸지 않는다.
TEST(SkeletonBoneDetails_CopyPaste) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("spine"));
    SkeletonBoneRows& rows = bench.Rows();
    const uint64 group = SkeletonBoneRows::KeyOf(SkeletonBoneRow::Bone);
    const uint64 location = SkeletonBoneRows::KeyOf(SkeletonBoneRow::BoneLocation);
    const uint64 reference = SkeletonBoneRows::KeyOf(SkeletonBoneRow::ReferenceLocation);
    CHECK(rows.CanCopy(group) && rows.CanPaste(group) && rows.CanCopy(reference) &&
          !rows.CanPaste(reference) &&
          !rows.CanCopy(SkeletonBoneRows::KeyOf(SkeletonBoneRow::Name)));
    rows.OnCopy(reference);
    CHECK(TestClipboard().View() == StringView("X=15.000 Y=0.000 Z=0.000"));
    rows.OnPaste(location);
    CHECK(bench.Recorded("Paste Transform") &&
          bench.Shows(Posed, TransformRow::Location, 15.0, 0.0, 0.0));

    REQUIRE(TypeNumber(bench.Entry(TransformRow::Scale, 2), "3"));
    rows.OnCopy(group);
    REQUIRE(bench.Show("hand"));
    bench.records = bench.UndoCount();
    rows.OnPaste(group);
    CHECK(bench.Recorded("Paste Transform") &&
          bench.Shows(Posed, TransformRow::Location, 15.0, 0.0, 0.0) &&
          bench.Shows(Posed, TransformRow::Scale, 1.0, 1.0, 3.0));

    REQUIRE(TestClipboard().TryAssign("X=1 Y=2 Z=3"));
    WarningCapture warnings;
    rows.OnPaste(group);
    rows.OnPaste(location);
    CHECK(warnings.Take() == 1u && bench.Recorded("Paste Transform") &&
          bench.Shows(Posed, TransformRow::Location, 1.0, 2.0, 3.0));
    REQUIRE(TestClipboard().TryAssign("nothing"));
    rows.OnPaste(location);
    CHECK(warnings.Take() == 1u && bench.Unchanged());
}

// 값을 치다가 다른 본을 고르면 확정은 치던 칸이 보이던 본의 것이다.
TEST(SkeletonBoneDetails_LateCommit) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("spine"));
    ui::SpinBox* const spin = bench.Entry(TransformRow::Location, 1).Spin();
    REQUIRE(spin != nullptr);
    CHECK(bench.app.SetFocus(SectionTestUser, *spin));
    CHECK(bench.app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(spin->Editor() != nullptr && spin->Editor()->SetText("8") &&
            bench.Pick(SkeletonItemKind::Bone, "hand"));
    spin->Editor()->OnFocusLost(SectionTestUser);
    CHECK(bench.Recorded("Set Location") &&
          bench.Moved("spine").Equals(Vec3d(0.0, 8.0, 0.0), Tolerance) &&
          bench.Moved("hand") == Vec3d());
    bench.Frames();
    CHECK(bench.Rows().NameBox()->Editor().GetText() == "hand");
}

// 이 LOD가 평가하지 않는 본과 그리는 메시에 없는 본, 로드 전에는 빈 값이고 고칠 수 없다. 값이
// 돌아오면 다시 보인다. 읽지 못하면 한 번만 알린다.
TEST(SkeletonBoneDetails_NeedsDrawnBone) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("hand"));
    bench.preview->bones[2].evaluated = false;
    bench.Frames();
    CHECK(bench.IsBlank(Posed, TransformRow::Location, 0) &&
          bench.Shows(Reference, TransformRow::Location, 5.0, 0.0, 0.0) &&
          !bench.Describe(SkeletonBoneRow::BoneLocation).enabled &&
          !bench.Rows().CanCopy(SkeletonBoneRows::KeyOf(SkeletonBoneRow::Bone)));
    const SkeletonItemRef both[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                    bench.Ref(SkeletonItemKind::Bone, "hand")};
    REQUIRE(bench.Show(both));
    CHECK(bench.IsBlank(Posed, TransformRow::Scale, 0) &&
          !bench.Describe(SkeletonBoneRow::Bone).enabled);
    bench.preview->bones[2].evaluated = true;
    bench.Frames();
    CHECK(!bench.IsBlank(Posed, TransformRow::Scale, 0) &&
          bench.Describe(SkeletonBoneRow::Bone).enabled);

    // "tail"은 스켈레톤에만 있다.
    REQUIRE(bench.Show("tail"));
    CHECK(bench.Rows().NameBox()->Editor().GetText() == "tail" &&
          bench.IsBlank(Posed, TransformRow::Location, 0) &&
          bench.IsBlank(Reference, TransformRow::Location, 0) &&
          !bench.Describe(SkeletonBoneRow::Reference).enabled);

    REQUIRE(bench.Show("spine"));
    const auto key = bench.preview->key;
    bench.preview->key = {};
    bench.Frames();
    CHECK(bench.IsBlank(Posed, TransformRow::Location, 0));
    bench.preview->key = key;
    WarningCapture warnings;
    bench.preview->failure = ErrorCode::OutOfMemory;
    bench.Frames();
    CHECK(warnings.Take() == 1u && bench.IsBlank(Posed, TransformRow::Location, 0));
    bench.preview->failure = ErrorCode::None;
    bench.Frames();
    CHECK(warnings.Take() == 0u && bench.Shows(Posed, TransformRow::Location, 20.0, 0.0, 0.0));
}

// 놓은 뒤에는 자세가 바뀌어도, 남은 칸을 써도 아무 일이 없다. 끄던 중이면 미리 보기도 끝난다.
TEST(SkeletonBoneDetails_Disconnect) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready && bench.Show("spine"));
    const auto location = bench.Rows().ValueBox(Posed, TransformRow::Location);
    ui::SpinBox* const spin = location->Vector()->Entry(0)->Spin();
    REQUIRE(spin != nullptr && bench.Grab(*spin));
    bench.Pull(40.0f);
    REQUIRE(bench.pose->IsPreviewing());
    bench.panel->Disconnect();
    CHECK(!bench.pose->IsPreviewing());
    bench.Drop();
    CHECK(bench.Unchanged() && bench.pose->Offsets().IsEmpty());
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "hand") &&
            TypeNumber(*location->Vector()->Entry(2), "3"));
    CHECK(bench.Unchanged() && bench.Rows().RootCount() == 0u);
}

// 탭은 고른 것이 본이면 본, 소켓이 있으면 소켓의 값을 보인다. 자세가 없으면 본의 패널이 없다.
TEST(SkeletonDetailsTab_SwitchesBonesAndSockets) {
    BoneDetailsBench bench;
    REQUIRE(bench.ready);
    Allocator& allocator = bench.assets.scene.allocator;
    auto editing = SharedPtr<SkeletonEditing>::TryMake(allocator, allocator);
    REQUIRE(editing &&
            editing.Value()->Start({.document = bench.assets.scene.bodyDoc,
                                    .packages = &bench.assets.scene.assets.session.Packages(),
                                    .mesh = bench.assets.scene.body,
                                    .state = bench.state,
                                    .platform = BoneDetailsBench::Clipboard()}));
    for (const bool hasPose : {true, false}) {
        editor::SkeletonDetailsTab tab(allocator);
        REQUIRE(tab.Start({.state = bench.state,
                           .editing = editing.Value(),
                           .bones = hasPose ? bench.pose : SharedPtr<SkeletonBonePose>(),
                           .poseSource = SharedPtr<editor::SkeletonPoseSource>(bench.preview),
                           .shaper = bench.assets.scene.shaper,
                           .platform = BoneDetailsBench::Clipboard()}));
        const auto content = tab.Content();
        REQUIRE(content && tab.Panel() != nullptr && (tab.BonePanel() != nullptr) == hasPose);
        const auto shown = [](const ui::Element* element) noexcept {
            return element != nullptr && element->GetVisibility() != ui::Visibility::Collapsed;
        };
        REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine"));
        CHECK(shown(tab.BonePanel()) == hasPose && shown(tab.Panel()) == !hasPose);
        const SkeletonItemRef mixed[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                         bench.Ref(OnMesh, "Grip")};
        REQUIRE(bench.Pick(mixed));
        CHECK(!shown(tab.BonePanel()) && shown(tab.Panel()));
        // 아무것도 고르지 않은 때의 안내 글은 소켓의 패널이 보인다.
        bench.state->Selection().Clear();
        CHECK(!shown(tab.BonePanel()) && shown(tab.Panel()));
        tab.Release();
    }

    editing.Value()->Release();
}

} // namespace skeleton_bone_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
