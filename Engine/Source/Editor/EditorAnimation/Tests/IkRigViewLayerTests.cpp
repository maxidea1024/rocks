#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewSkeleton.h"
#include "../Private/Rig/IkRigActions.h"
#include "../Private/Rig/IkRigSelection.h"
#include "../Private/Rig/IkRigState.h"
#include "../Private/Rig/Preview/IkRigGoalDrag.h"
#include "../Private/Rig/Preview/IkRigViewLayer.h"
#include "AnimationPreviewPickTestSupport.h"
#include "IkRigPreviewTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportKey.h>
#include <IkRig/IkRigChain.h>
#include <RenderData/RenderSimpleElements.h>
#include <SkeletonView/SkeletonDraw.h>

// IK Rig viewport의 목표 상자, 본의 색, 고르기, 끌기다(Docs/Design/IkRig 6.9절).
namespace ik_rig_view_layer_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_preview_pick_test_support;
using namespace rocks::editor::ik_rig_preview_test_support;

namespace {

constexpr uint32 BoxLines = 12;
constexpr uint32 RootBone = 0;

struct LayerBench : RigPreviewBench {
    LayerBench() noexcept : out(screen.allocator) {
    }

    IkRigViewLayer& Layer() noexcept {
        return Preview().Layer();
    }

    IkRigGoalGizmo& Gizmo() noexcept {
        return Layer().Gizmo();
    }

    AnimationPreviewSkeleton& Skeleton() noexcept {
        return *Preview().Panel()->Skeleton();
    }

    IkRigSelection& Selection() noexcept {
        return window->State().Selection();
    }

    IkRigItem Goal(StringView name = "arm_goal") noexcept {
        return {.kind = IkRigItemKind::Goal, .name = assets.Intern(name)};
    }

    IkRigItem Bone(StringView name) noexcept {
        return {.kind = IkRigItemKind::Bone, .name = assets.Intern(name)};
    }

    bool Select(std::initializer_list<IkRigItem> items) noexcept {
        return Selection().SetItems(Span<const IkRigItem>(items.begin(), items.size())).IsOk() &&
               Settle();
    }

    bool Picked(std::initializer_list<IkRigItem> expected) noexcept {
        const Span<const IkRigItem> items = Selection().Items();
        bool same = items.Size() == expected.size();
        for (usize index = 0; same && index < items.Size(); ++index) {
            same = items[index] == expected.begin()[index];
        }

        return same;
    }

    bool Draw() noexcept {
        out.Clear();
        return Skeleton().DrawElements(render::ViewDesc{}, out).IsOk();
    }

    // 목표 goal의 상자를 이루는 선이다.
    Array<render::RenderSimpleLine> BoxOf(uint32 goal = 0) noexcept {
        Array<render::RenderSimpleLine> box(screen.allocator);
        for (const render::RenderSimpleLine& line :
             out.Lines(render::RenderDepthGroup::Foreground)) {
            if (line.hitProxy == FirstIkRigGoalElement + goal) {
                CHECK(box.TryPushBack(line));
            }
        }

        return box;
    }

    // 그린 화면을 눌러 element를 받는 클릭 하나다.
    bool Pick(uint32 element, input::Key held = input::Key::None) noexcept {
        return Draw() && ClickPreview(*this, held) && AnswerPreviewPick(*this, element) && Settle();
    }

    EditorViewportPointer At(const Vec2d& pixel) noexcept {
        EditorViewportPointer pointer;
        pointer.pixel = pixel;
        pointer.dpiScale = View().DpiScale();
        return pointer;
    }

    // gizmo의 원점에서 World로 offset만큼 떨어진 픽셀이다.
    Vec2d PixelAt(const Vec3d& offset = {}) noexcept {
        const Optional<EditorViewportGizmoFrame> frame = Gizmo().Frame();
        CHECK(frame.HasValue());
        return frame.HasValue() ? PixelInView(View(), frame.Value().origin + offset) : Vec2d();
    }

    // part가 잡히는 픽셀이다. 원점 둘레를 훑는다.
    Optional<Vec2d> FindPart(EditorViewportGizmoPart part) noexcept {
        constexpr double Reach = 180.0;
        constexpr double Stride = 3.0;
        const Vec2d origin = PixelAt();
        for (double y = -Reach; y <= Reach; y += Stride) {
            for (double x = -Reach; x <= Reach; x += Stride) {
                const Vec2d pixel(origin.x + x, origin.y + y);
                Layer().OnHover(Optional<EditorViewportPointer>(At(pixel)));
                if (Gizmo().Hovered() == part) {
                    return pixel;
                }
            }
        }

        return {};
    }

    // 목표를 고르고 part를 잡는다.
    bool Grab(EditorViewportGizmoMode mode, EditorViewportGizmoPart part) noexcept {
        if (!Draw()) {
            return false;
        }

        Gizmo().SetMode(mode);
        const Optional<Vec2d> pixel = FindPart(part);
        if (!pixel.HasValue()) {
            return false;
        }

        grabbed = pixel.Value();
        return Layer().OnPress(At(grabbed));
    }

    // 잡은 자리에서 World로 offset만큼 끈다.
    Vec2d Dragged(const Vec3d& offset) noexcept {
        const Vec2d from = PixelAt();
        const Vec2d to = PixelAt(offset);
        return Vec2d(grabbed.x + to.x - from.x, grabbed.y + to.y - from.y);
    }

    usize Records() noexcept {
        return assets.History().UndoCount();
    }

    const IkRigGoalPreview& Written(usize goal = 0) noexcept {
        return assets.Rig().goals[goal].preview;
    }

    bool PressKey(input::Key key) noexcept {
        return screen.Key(key) && screen.Key(key, false);
    }

    SceneViewElements out;
    Vec2d grabbed{};
};

Vec3d SizeOf(Span<const render::RenderSimpleLine> lines) noexcept {
    Box<double> box = Box<double>::Empty();
    for (const render::RenderSimpleLine& line : lines) {
        box = box.ExpandedToInclude(line.start).ExpandedToInclude(line.end);
    }

    return box.Size();
}

} // namespace

// --- 그리기 ---

TEST(EditorAnimation_IkRigViewLayer_DrawsTheGoals) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Draw());
    const auto box = bench.BoxOf();
    REQUIRE(box.Size() == BoxLines);
    // 처음 크기는 한 변이 7cm고, 굵기는 에셋의 것에 목표의 배율을 곱한 것이다.
    const Vec3d size = SizeOf(box.View());
    CHECK(IsNear(size.x, 7.0) && IsNear(size.y, 7.0) && IsNear(size.z, 7.0));
    CHECK(IsNear(box[0].thickness, 0.7 * 0.7));
    const uint32 idle = box[0].color;

    REQUIRE(bench.Select({bench.Goal()}) && bench.Draw());
    const auto selected = bench.BoxOf();
    REQUIRE(selected.Size() == BoxLines);
    CHECK(selected[0].color != idle);
    CHECK(selected[0].color == SkeletonAccentColor(LinearColor(0.0f, 1.0f, 0.0f)));

    // 상자는 재생하는 본에 차이를 더한 자리에 있다.
    REQUIRE(bench.HoldArm(Vec3d(0.0, 9.0, 0.0)) && bench.Draw());
    const auto moved = bench.BoxOf();
    REQUIRE(moved.Size() == BoxLines);
    CHECK(IsNear(moved[0].start.y, selected[0].start.y + 9.0));

    REQUIRE(bench.assets.Change<IkRig>(bench.assets.Asset(RigId), [](IkRig& rig) noexcept {
        rig.previewSettings.drawsGoals = false;
        return true;
    }));
    REQUIRE(bench.Settle() && bench.Draw());
    CHECK(bench.BoxOf().IsEmpty());
}

TEST(EditorAnimation_IkRigViewLayer_PaintsTheLastTouchedList) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Draw());
    const SkeletonPose& pose = bench.Skeleton().Pose();
    const uint32 blue = SkeletonAccentColor(LinearColor(0.0f, 0.0f, 1.0f));
    const uint32 red = SkeletonAccentColor(LinearColor(1.0f, 0.0f, 0.0f));
    CHECK(bench.Layer().Accents(pose).IsEmpty());

    auto solvers = bench.assets.Edits().Solvers();
    REQUIRE(solvers && bench.Selection().SetSolvers(solvers.Value().View()));
    Span<const uint32> accents = bench.Layer().Accents(pose);
    REQUIRE(accents.Size() == pose.Joints().Size());
    CHECK(accents[ArmBone] == blue && accents[RootBone] == 0);

    // 이을 수 있는 사슬은 본이 모두 파랑이고, 거꾸로 적은 사슬은 두 끝이 빨강이다.
    Array<Name> made(bench.screen.allocator);
    const Name root = bench.assets.Intern("root");
    const Name arm = bench.assets.Intern("arm");
    const IkRigChainRequest chains[] = {{.name = "Good", .startBone = root, .endBone = arm},
                                        {.name = "Bad", .startBone = arm, .endBone = root},
                                        {.name = "Half", .startBone = arm}};
    REQUIRE(bench.assets.Edits().AddChains(chains, {}, made) && made.Size() == 3);
    REQUIRE(bench.Settle());
    REQUIRE(bench.Selection().SetChains(Span<const Name>(&made[0], 1)));
    accents = bench.Layer().Accents(pose);
    REQUIRE(accents.Size() == pose.Joints().Size());
    CHECK(accents[RootBone] == blue && accents[ArmBone] == blue);

    REQUIRE(bench.Selection().SetChains(Span<const Name>(&made[1], 1)));
    accents = bench.Layer().Accents(pose);
    CHECK(accents[RootBone] == red && accents[ArmBone] == red);

    REQUIRE(bench.Selection().SetChains(Span<const Name>(&made[2], 1)));
    accents = bench.Layer().Accents(pose);
    CHECK(accents[RootBone] == 0 && accents[ArmBone] == blue);

    // 본이나 목표를 고르면 사라진다.
    REQUIRE(bench.Select({bench.Bone("arm")}));
    CHECK(bench.Layer().Accents(pose).IsEmpty());
}

// --- 고르기 ---

TEST(EditorAnimation_IkRigViewLayer_PicksGoalsAndBones) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving());
    auto solvers = bench.assets.Edits().Solvers();
    REQUIRE(solvers && bench.Selection().SetSolvers(solvers.Value().View()));

    REQUIRE(bench.Pick(FirstIkRigGoalElement));
    CHECK(bench.Picked({bench.Goal()}) && bench.Selection().Focus() == IkRigFocus::Items);
    CHECK(bench.Skeleton().Selection().Items().IsEmpty());

    // 그냥 누르면 바꾸고, Ctrl과 Shift는 더하고 뺀다.
    const uint32 arm = SkeletonJointElement(ArmBone);
    REQUIRE(bench.Pick(arm));
    CHECK(bench.Picked({bench.Bone("arm")}));
    const Span<const SkeletonItemRef> shown = bench.Skeleton().Selection().Items();
    REQUIRE(shown.Size() == 1);
    CHECK(shown[0].kind == SkeletonItemKind::Bone && shown[0].name == bench.assets.Intern("arm"));
    REQUIRE(bench.Pick(FirstIkRigGoalElement, input::Key::LeftControl));
    CHECK(bench.Picked({bench.Bone("arm"), bench.Goal()}));
    REQUIRE(bench.Pick(arm, input::Key::LeftShift));
    CHECK(bench.Picked({bench.Goal()}));

    // 모르는 번호는 없던 일이다. 빈 곳은 비우지만 솔버는 그대로다.
    REQUIRE(bench.Pick(FirstIkRigGoalElement + 7));
    CHECK(bench.Picked({bench.Goal()}));
    REQUIRE(bench.Pick(0));
    CHECK(bench.Picked({}) && bench.Selection().Focus() == IkRigFocus::Asset);
    CHECK(bench.Selection().Solvers().Size() == 1);
}

// 답을 기다리는 동안 목표를 지우면 그 자리에 온 다른 목표를 고르지 않는다.
TEST(EditorAnimation_IkRigViewLayer_DropsTheAnswerForARemovedGoal) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving());
    REQUIRE(!bench.assets.AddGoal("root_goal", "root").IsNone() && bench.Settle());
    REQUIRE(bench.Draw() && bench.BoxOf(1).Size() == BoxLines && ClickPreview(bench));
    const Name arm = bench.assets.Intern("arm_goal");
    REQUIRE(bench.assets.Edits().Remove({.goals = Span<const Name>(&arm, 1)}) && bench.Settle());
    REQUIRE(AnswerPreviewPick(bench, FirstIkRigGoalElement));
    CHECK(bench.Picked({}));
}

// 사각형은 본만 고르고, 고른 목표를 대신한다.
TEST(EditorAnimation_IkRigViewLayer_PicksBonesInARectangle) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Select({bench.Goal()}));
    const SkeletonItemRef joints[] = {
        {.kind = SkeletonItemKind::Bone, .name = bench.assets.Intern("root")},
        {.kind = SkeletonItemKind::Bone, .name = bench.assets.Intern("arm")}};
    bench.Layer().OnJointsPicked(joints, {});
    REQUIRE(bench.Settle());
    CHECK(bench.Picked({bench.Bone("root"), bench.Bone("arm")}));
    CHECK(bench.Skeleton().Selection().Items().Size() == 2);
    bench.Layer().OnJointsPicked({}, {});
    REQUIRE(bench.Settle());
    CHECK(bench.Picked({}) && bench.Skeleton().Selection().Items().IsEmpty());
}

// 메시를 바꾸는 동안 뼈대가 비어도 고른 본은 남는다.
TEST(EditorAnimation_IkRigViewLayer_KeepsTheBoneOverAMeshChange) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Select({bench.Bone("arm")}));
    REQUIRE(bench.UseMesh(BearId));
    CHECK(bench.Picked({bench.Bone("arm")}));
    const Span<const SkeletonItemRef> shown = bench.Skeleton().Selection().Items();
    REQUIRE(shown.Size() == 1);
    CHECK(shown[0].name == bench.assets.Intern("arm"));
}

TEST(EditorAnimation_IkRigViewLayer_StopsAfterRelease) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Select({bench.Goal()}));
    const SharedPtr<IkRigWindow> window = bench.window;
    const usize records = bench.Records();
    bench.CloseContent();
    IkRigViewLayer& layer = window->Preview()->Layer();
    const SkeletonItemRef joint{.kind = SkeletonItemKind::Bone, .name = bench.assets.Intern("arm")};
    layer.OnJointsPicked(Span<const SkeletonItemRef>(&joint, 1), {});
    layer.Update();
    CHECK(window->State().Selection().Items().Size() == 1);
    CHECK(window->State().Selection().Items()[0].kind == IkRigItemKind::Goal);
    CHECK(!layer.Gizmo().Frame().HasValue() && !window->GoalDrag().CanBegin());
    layer.Release();
    CHECK(bench.Records() == records);
}

TEST(EditorAnimation_IkRigViewLayer_FramesTheSelection) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Draw());
    const SkeletonPose& pose = bench.Skeleton().Pose();
    CHECK(!bench.Layer().FocusBounds(pose).HasValue());

    // 점 하나는 가장 작은 구다.
    REQUIRE(bench.Select({bench.Goal()}));
    const Optional<Box<double>> goal = bench.Layer().FocusBounds(pose);
    REQUIRE(goal.HasValue());
    CHECK(IsNear(goal.Value().Center().x, pose.Transforms()[ArmBone].translation.x));
    CHECK(IsNear(goal.Value().HalfExtents().x, 10.0));

    // 본은 바로 아래 본까지 담는다.
    REQUIRE(bench.Select({bench.Bone("root")}));
    const Optional<Box<double>> root = bench.Layer().FocusBounds(pose);
    REQUIRE(root.HasValue());
    CHECK(root.Value().Contains(pose.Transforms()[RootBone].translation));
    CHECK(root.Value().Contains(pose.Transforms()[ArmBone].translation));
}

// --- 끌기 ---

TEST(EditorAnimation_IkRigViewLayer_MovesAGoal) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Draw());
    CHECK(!bench.Gizmo().Frame().HasValue() && !bench.Gizmo().CanCycleMode());
    REQUIRE(bench.Select({bench.Goal()}));
    const double start = bench.SolvedArm();
    const usize records = bench.Records();
    REQUIRE(bench.Grab(EditorViewportGizmoMode::Translate, EditorViewportGizmoPart::TranslateX));
    bench.Layer().OnDrag(bench.At(bench.Dragged(Vec3d(20.0, 0.0, 0.0))));
    REQUIRE(bench.Step(0.0));

    // 끄는 동안에는 미리 보기만 바뀐다.
    const Span<const IkRigGoalOffset> held = bench.Preview().Solver().HeldGoals();
    REQUIRE(held.Size() == 1);
    const Vec3d offset = held[0].position;
    CHECK(offset.x > 5.0 && IsNear(offset.y, 0.0) && IsNear(offset.z, 0.0));
    CHECK(IsNear(bench.SolvedArm(), start + offset.x));
    CHECK(bench.Written().positionOffset == Vec3d::Zero() && bench.Records() == records);
    REQUIRE(bench.Draw());
    CHECK(bench.Layer().Guide()->Guide().HasValue());

    // 놓으면 한 번 쓰고, 에셋의 값이 그 자리를 잇는다.
    bench.Layer().OnRelease(bench.At(bench.Dragged(Vec3d(20.0, 0.0, 0.0))));
    CHECK(!bench.Gizmo().IsDragging() && bench.Records() == records + 1);
    CHECK(bench.assets.History().NextUndoTitle() == "Move Goals");
    const double written = bench.Written().positionOffset.x;
    CHECK(written > 5.0);
    REQUIRE(bench.Step(0.0));
    CHECK(IsNear(bench.SolvedArm(), start + written));
    REQUIRE(bench.Settle());
    CHECK(bench.Preview().Solver().HeldGoals().IsEmpty());
    CHECK(IsNear(bench.SolvedArm(), start + written));

    REQUIRE(bench.assets.Undo() && bench.Settle());
    CHECK(bench.Written().positionOffset == Vec3d::Zero() && IsNear(bench.SolvedArm(), start));
}

// 세부 창이 읽는 본의 자리는 솔버가 푼 것이다.
TEST(EditorAnimation_IkRigViewLayer_ReadsTheSolvedBone) {
    LayerBench bench;
    REQUIRE(bench.ready && bench.Open());
    CHECK(!bench.Preview().ReadBone(bench.assets.Intern("arm")).HasValue());
    REQUIRE(bench.UseMesh(AntId) && bench.AddArmSolver());
    REQUIRE(bench.HoldArm(Vec3d(12.0, 0.0, 0.0)));
    const Optional<Transform> arm = bench.Preview().ReadBone(bench.assets.Intern("arm"));
    REQUIRE(arm.HasValue());
    CHECK(IsNear(arm.Value().translation.x, bench.SolvedArm()));
    CHECK(!bench.Preview().ReadBone(bench.assets.Intern("tail")).HasValue());
}

// 세부 창이 끄는 동안에는 gizmo가 잡히지 않는다.
TEST(EditorAnimation_IkRigViewLayer_SharesTheDragWithTheDetails) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Select({bench.Goal()}) && bench.Draw());
    CHECK(bench.Gizmo().Frame().HasValue());
    IkRigGoalDrag& drag = bench.window->GoalDrag();
    const Name goal = bench.assets.Intern("arm_goal");
    REQUIRE(drag.Begin(Span<const Name>(&goal, 1)));
    CHECK(!bench.Grab(EditorViewportGizmoMode::Translate, EditorViewportGizmoPart::TranslateX));
    CHECK(drag.IsActive());
    drag.Cancel();
    REQUIRE(bench.Grab(EditorViewportGizmoMode::Translate, EditorViewportGizmoPart::TranslateX));
    CHECK(drag.IsActive());
    bench.Layer().OnPressLost();
    CHECK(!drag.IsActive());
}

// 고른 목표를 모두 같은 만큼 옮긴다. 자리는 마지막, 축은 처음 고른 것이다.
TEST(EditorAnimation_IkRigViewLayer_MovesEverySelectedGoal) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving());
    REQUIRE(!bench.assets.AddGoal("root_goal", "root").IsNone() && bench.Settle());
    const Name root = bench.assets.Intern("root_goal");
    REQUIRE(bench.assets.Edits().EditGoals(
        Span<const Name>(&root, 1), "Turn", [](IkRigGoal& goal) noexcept {
            goal.preview.positionOffset = Vec3d(0.0, 4.0, 0.0);
            goal.preview.rotationOffset =
                Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> / 2.0);
            return Result<bool>::Success(true);
        }));
    REQUIRE(bench.Settle() && bench.Select({bench.Goal("root_goal"), bench.Goal()}));
    REQUIRE(bench.Draw());
    const Optional<EditorViewportGizmoFrame> frame = bench.Gizmo().Frame();
    REQUIRE(frame.HasValue());
    CHECK(IsNear(frame.Value().origin.x, bench.SolvedArm()));
    const Vec3d along = frame.Value().axisX;

    REQUIRE(bench.Grab(EditorViewportGizmoMode::Translate, EditorViewportGizmoPart::TranslateX));
    const Vec2d to = bench.Dragged(along * 15.0);
    bench.Layer().OnDrag(bench.At(to));
    bench.Layer().OnRelease(bench.At(to));
    const Vec3d arm = bench.Written(0).positionOffset;
    const Vec3d moved = bench.Written(1).positionOffset - Vec3d(0.0, 4.0, 0.0);
    CHECK(arm.Length() > 3.0 && IsNear((arm - moved).Length(), 0.0));
    CHECK(IsNear(Dot(arm, along), arm.Length()));
}

TEST(EditorAnimation_IkRigViewLayer_RotatesAGoal) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Select({bench.Goal()}) && bench.Draw());
    // 처음 모드는 회전이고 크기는 없다. 돌려 가며 바꿔도 이동과 회전뿐이다.
    IkRigGoalGizmo& gizmo = bench.Gizmo();
    CHECK(gizmo.IsModeActive(EditorViewportGizmoMode::Rotate));
    CHECK(!gizmo.CanSetMode(EditorViewportGizmoMode::Scale));
    gizmo.CycleMode();
    CHECK(gizmo.Mode() == EditorViewportGizmoMode::Translate);
    gizmo.CycleMode();
    CHECK(gizmo.Mode() == EditorViewportGizmoMode::Rotate);

    const usize records = bench.Records();
    REQUIRE(bench.Grab(EditorViewportGizmoMode::Rotate, EditorViewportGizmoPart::RotateZ));
    const Vec2d to(bench.grabbed.x + 30.0, bench.grabbed.y + 30.0);
    bench.Layer().OnDrag(bench.At(to));
    bench.Layer().OnRelease(bench.At(to));
    CHECK(bench.Records() == records + 1);
    CHECK(bench.assets.History().NextUndoTitle() == "Rotate Goals");
    const Quatd turned = bench.Written().rotationOffset;
    CHECK(bench.Written().positionOffset == Vec3d::Zero());
    CHECK(math::Abs(turned.z) > 0.01 && IsNear(turned.x, 0.0) && IsNear(turned.y, 0.0));
}

// Escape, 실행 취소, 제자리에 놓기는 아무것도 쓰지 않는다.
TEST(EditorAnimation_IkRigViewLayer_DropsADrag) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Select({bench.Goal()}));
    const double start = bench.SolvedArm();
    const usize records = bench.Records();
    const auto drag = [&bench]() noexcept {
        const bool grabbed =
            bench.Grab(EditorViewportGizmoMode::Translate, EditorViewportGizmoPart::TranslateX);
        bench.Layer().OnDrag(bench.At(bench.Dragged(Vec3d(20.0, 0.0, 0.0))));
        return grabbed && bench.Preview().Solver().HeldGoals().Size() == 1;
    };
    REQUIRE(drag());
    CHECK(bench.Layer().OnKey({.key = input::Key::Escape, .down = true}));
    CHECK(!bench.Gizmo().IsDragging() && bench.Preview().Solver().HeldGoals().IsEmpty());
    bench.Layer().OnRelease(bench.At(bench.grabbed));
    REQUIRE(bench.Settle());
    CHECK(bench.Records() == records && IsNear(bench.SolvedArm(), start));
    // 끌지 않을 때의 Escape는 다른 쪽의 것이다.
    CHECK(!bench.Layer().OnKey({.key = input::Key::Escape, .down = true}));

    REQUIRE(drag());
    REQUIRE(bench.assets.Undo() && bench.Settle());
    CHECK(!bench.Gizmo().IsDragging() && bench.Preview().Solver().HeldGoals().IsEmpty());
    REQUIRE(bench.assets.Redo() && bench.Settle());
    CHECK(bench.Records() == records);

    REQUIRE(bench.Select({bench.Goal()}) && drag());
    bench.Layer().OnRelease(bench.At(bench.grabbed));
    CHECK(bench.Records() == records);
    REQUIRE(bench.Settle());
    CHECK(IsNear(bench.SolvedArm(), start));
}

// 읽기만 하는 rig도 목표를 끌어 본다. 놓은 값은 이 창에만 있고 Reset이 버린다.
TEST(EditorAnimation_IkRigViewLayer_TriesAReadOnlyRig) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving());
    REQUIRE(bench.assets.Packages().MarkWriteProtected(FixedId(RigId)));
    REQUIRE(bench.Select({bench.Goal()}));
    const double start = bench.SolvedArm();
    const usize records = bench.Records();
    const auto move = [&bench]() noexcept {
        const bool grabbed =
            bench.Grab(EditorViewportGizmoMode::Translate, EditorViewportGizmoPart::TranslateX);
        const Vec2d to = bench.Dragged(Vec3d(20.0, 0.0, 0.0));
        bench.Layer().OnDrag(bench.At(to));
        bench.Layer().OnRelease(bench.At(to));
        return grabbed && bench.Settle() && bench.Step(0.0);
    };
    REQUIRE(move());
    const double once = bench.SolvedArm();
    CHECK(once > start + 5.0);
    CHECK(bench.Records() == records && bench.Written().positionOffset == Vec3d::Zero());

    // 다음 끌기는 놓은 자리에서 잇고, 그만두면 그 자리로 돌아간다.
    REQUIRE(move());
    const double twice = bench.SolvedArm();
    CHECK(twice > once + 5.0);
    REQUIRE(bench.Grab(EditorViewportGizmoMode::Translate, EditorViewportGizmoPart::TranslateX));
    bench.Layer().OnDrag(bench.At(bench.Dragged(Vec3d(20.0, 0.0, 0.0))));
    CHECK(bench.Layer().OnKey({.key = input::Key::Escape, .down = true}));
    REQUIRE(bench.Settle() && bench.Step(0.0));
    CHECK(IsNear(bench.SolvedArm(), twice));

    REQUIRE(bench.content.commands->Execute(IkRigResetCommand));
    REQUIRE(bench.Settle() && bench.Step(0.0));
    CHECK(bench.Preview().Solver().HeldGoals().IsEmpty() && IsNear(bench.SolvedArm(), start));
    CHECK(bench.Records() == records);
}

// --- 키 ---

TEST(EditorAnimation_IkRigViewLayer_DeletesTheSelection) {
    LayerBench bench;
    REQUIRE(bench.OpenSolving() && bench.Pick(SkeletonJointElement(ArmBone)));
    // 본은 지우지 않는다.
    const usize records = bench.Records();
    REQUIRE(bench.PressKey(input::Key::Delete));
    CHECK(bench.Records() == records);

    REQUIRE(bench.Pick(FirstIkRigGoalElement));
    REQUIRE(bench.PressKey(input::Key::Delete));
    CHECK(bench.Records() == records + 1 && bench.assets.Rig().goals.IsEmpty());
    REQUIRE(bench.Settle() && bench.Draw());
    CHECK(bench.Picked({}) && bench.BoxOf().IsEmpty());

    REQUIRE(bench.assets.Undo() && bench.Settle());
    REQUIRE(bench.Pick(FirstIkRigGoalElement) && bench.PressKey(input::Key::Backspace));
    CHECK(bench.assets.Rig().goals.IsEmpty());
}

} // namespace ik_rig_view_layer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
