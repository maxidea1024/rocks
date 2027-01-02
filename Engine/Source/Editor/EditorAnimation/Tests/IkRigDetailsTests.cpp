#include "../Private/Details/AnimationCells.h"
#include "../Private/Rig/IkRigDetails.h"
#include "../Private/Rig/IkRigState.h"
#include "../Private/Rig/IkRigTransformRows.h"
#include "../Private/Rig/Preview/IkRigGoalDrag.h"
#include "AnimationBlendWindowTestBench.h"
#include "IkRigMeshTestSupport.h"
#include "InspectorRowsTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiFramework/Controls/SegmentedControl.h>

// IK Rig 창의 세부 창 시험이다(Docs/Design/IkRig 6.11절). 진짜 속성 화면에 배치를 건다.
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;
using namespace inspector_rows_test_support;
using animation_blend_grid_test_support::GridBenchBase;
using animation_blend_window_test_support::BlendWindowBench;

constexpr StringView GoalCategory = "Goal Settings";
constexpr StringView ViewportCategory = "Viewport Goal Settings";
constexpr StringView TransformCategory = "Transforms";
// 왼손과 오른손의 기준 자세다. 본마다 10cm 위고 root부터 아홉째다.
constexpr double HandHeight = 90.0;

using Pose = IkRigTransformRows::Pose;

bool IsNear(Optional<double> value, double expected) noexcept {
    return value.HasValue() && math::Abs(value.Value() - expected) <= 1.0e-3;
}

struct RigScene : RigBench {
    RigScene() noexcept : rigEdits(Args()) {
        ready = ready && UseRigMesh(*this, MannequinBones);
        if (ready) {
            solver = AddSolver<FullBodyIkSolverDefinition>();
            left = AddGoal("left", "hand_l", Span<const ObjectHandle>(&solver, 1));
            right = AddGoal("right", "hand_r", Span<const ObjectHandle>(&solver, 1));
        }
    }

    IkRigEdits rigEdits;
    ObjectHandle solver;
    Name left;
    Name right;
};

struct DetailsBench : InspectorRows {
    DetailsBench() noexcept
        : InspectorRows(screen.allocator), state(rig.env.allocator, TextContextSnapshot::Source()),
          cells(rig.env.allocator), drag(rig.env.allocator), editors(rig.env.allocator) {
        ready =
            rig.ready && RegisterDefaultValueEditors(editors) && state.Start(rig.Args()) && Open();
    }

    ~DetailsBench() noexcept {
        if (details) {
            details->Release();
        }

        if (view) {
            CHECK(view->SetTargets({}));
        }

        view.Reset();
        screen.app.SetRoot({});
        drag.Release();
        cells.Clear();
        state.Release();
    }

    bool Open() noexcept {
        Allocator& memory = rig.env.allocator;
        auto made = SharedPtr<IkRigDetails>::TryMake(memory, memory);
        auto shown = SharedPtr<InspectorView>::TryMake(
            screen.allocator, screen.allocator, screen.MakeShaper(), BlendWindowBench::Clipboard());
        drag.Start({.state = &state, .edits = &rig.rigEdits});
        if (!made || !shown ||
            !made.Value()->Start({.state = &state,
                                  .edits = &rig.rigEdits,
                                  .cells = &cells,
                                  .drag = &drag,
                                  .documents = &rig.documents})) {
            return false;
        }

        details = made.Value();
        view = shown.Value();
        view->SetAssetContext({.assets = &rig.assets.session});
        content.retarget = Delegate<Result<void>(const AssetDetailsTargets&)>::CreateRaw(
            this, &DetailsBench::Retarget);
        details->Attach(content);
        return view->Initialize({.editors = &editors, .instanceLayouts = details->Layouts()}) &&
               Retarget({}).IsOk();
    }

    Result<void> Retarget(const AssetDetailsTargets& targets) noexcept {
        ++retargets;
        if (targets.document == nullptr) {
            const ObjectHandle asset = rig.Asset(RigId);
            return view->SetTargets({.document = rig.document,
                                     .commands = &rig.fieldEdits,
                                     .objects = Span<const ObjectHandle>(&asset, 1)});
        }

        return view->SetTargets({.document = targets.document,
                                 .commands = targets.commands,
                                 .objects = targets.objects,
                                 .defaults = targets.defaults});
    }

    // 창의 프레임 하나다.
    void Frame() noexcept {
        (void)state.Update();
        drag.Update();
        details->Update();
    }

    bool SelectGoals(Span<const Name> goals) noexcept {
        Array<IkRigItem> items(rig.env.allocator);
        for (const Name goal : goals) {
            if (!items.TryPushBack({.kind = IkRigItemKind::Goal, .name = goal})) {
                return false;
            }
        }

        const bool isSelected = state.Selection().SetItems(items.View()).IsOk();
        Frame();
        return isSelected;
    }

    bool SelectGoal(Name goal) noexcept {
        return SelectGoals(Span<const Name>(&goal, 1));
    }

    bool SelectBone(StringView bone) noexcept {
        const IkRigItem item{.kind = IkRigItemKind::Bone, .name = rig.Intern(bone)};
        const bool isSelected = state.Selection().SetItems(Span<const IkRigItem>(&item, 1)).IsOk();
        Frame();
        return isSelected;
    }

    const IkRigGoal& Goal(usize index) noexcept {
        return rig.Rig().goals[index];
    }

    const Vec3d& Moved(usize index) noexcept {
        return Goal(index).preview.positionOffset;
    }

    usize Records() noexcept {
        return rig.History().UndoCount();
    }

    // 행의 이름 뒤에 붙는 단추다.
    SharedPtr<ui::Element> Extension(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (key == 0 || !Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeNameExtension(item, screen.allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    bool Route(ui::PointerEventType type, Vec2 delta = {}) noexcept {
        ui::PointerEvent event{type, grabbed};
        event.button = input::MouseButton::Left;
        event.delta = delta;
        event.hasDelta = delta != Vec2{};
        return screen.app.RoutePointer(event).IsOk() && screen.Paint();
    }

    // cell을 화면에 놓고 number번째 숫자 칸을 잡는다. 값은 아직 그대로다.
    bool Grab(const SharedPtr<ui::Element>& cell, uint32 number) noexcept {
        ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(cell, number);
        if (box == nullptr || box->Spin() == nullptr || !screen.SetRoot(cell)) {
            return false;
        }

        const ui::Geometry& geometry = box->Spin()->GetGeometry();
        grabbed = geometry.render.Apply(geometry.size * 0.5f);
        const bool isPressed = Route(ui::PointerEventType::Down);
        grabbed.x += 20.0f;
        return isPressed && Route(ui::PointerEventType::Move) && box->Spin()->IsDragging();
    }

    bool Pull(float pixels) noexcept {
        return Route(ui::PointerEventType::Move, Vec2{pixels, 0.0f});
    }

    bool Drop() noexcept {
        return Route(ui::PointerEventType::Up);
    }

    RigScene rig;
    GridBenchBase screen;
    IkRigState state;
    AnimationCells cells;
    IkRigGoalDrag drag;
    InspectorValueEditors editors;
    SharedPtr<IkRigDetails> details;
    AssetDetailsContent content;
    Vec2 grabbed{};
    int32 retargets = 0;
    bool ready = false;
};

} // namespace

TEST(EditorAnimation_IkRigDetails_ShowTheAssetFirst) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    bench.Frame();
    CHECK(bench.details->Shown() == IkRigDetails::View::Asset);
    CHECK(bench.Row("Preview Mesh", "previewMesh") != 0);
    CHECK(bench.Row(ViewportCategory, "previewSettings.drawsGoals") != 0);
    CHECK(bench.Row(ViewportCategory, "previewSettings.goalSize") != 0);
    // 목록은 다른 탭이 보인다.
    CHECK(bench.FindBelow(0, "goals") == 0 && bench.Category("IK Rig") == 0);
}

TEST(EditorAnimation_IkRigDetails_EditOneValueOfTwoGoalsInOneStep) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    const Name both[] = {bench.rig.left, bench.rig.right};
    const int32 retargets = bench.retargets;
    REQUIRE(bench.SelectGoals(both));
    CHECK(bench.details->Shown() == IkRigDetails::View::Goals);
    CHECK(bench.retargets == retargets);

    const uint64 row = bench.Row(GoalCategory, "positionAlpha");
    const SharedPtr<ui::Element> cell = bench.Cell(row);
    REQUIRE(cell && Number(cell.Get()) == Optional<double>(1.0) && !bench.CanReset(row));
    const usize steps = bench.rig.History().UndoCount();
    REQUIRE(Enter(cell.Get(), 0.25));
    CHECK(bench.Goal(0).preview.positionAlpha == 0.25f);
    CHECK(bench.Goal(1).preview.positionAlpha == 0.25f);
    CHECK(bench.rig.History().UndoCount() == steps + 1);

    // 이름과 본은 하나를 골랐을 때만 고친다.
    const SharedPtr<ui::Element> name = bench.Cell(bench.Row(GoalCategory, "name"));
    const SharedPtr<ui::Element> bone = bench.Cell(bench.Row(GoalCategory, "bone"));
    REQUIRE(name && bone);
    CHECK(!Part<ui::EditableTextBox>(name)->IsEnabled());
    CHECK(!Part<ui::SearchableComboBox>(bone)->IsEnabled());

    // 실행 취소한 값을 칸이 따른다.
    REQUIRE(bench.rig.Undo());
    bench.Frame();
    CHECK(Number(cell.Get()) == Optional<double>(1.0));
}

TEST(EditorAnimation_IkRigDetails_ResetAGoalValueToItsDefault) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const SharedPtr<ui::Element> cell = bench.Cell(bench.Row(ViewportCategory, "sizeMultiplier"));
    REQUIRE(cell && Enter(cell.Get(), 3.0));
    CHECK(bench.Goal(0).preview.sizeMultiplier == 3.0f);
    CHECK(bench.Goal(1).preview.sizeMultiplier == IkRigGoalPreview{}.sizeMultiplier);
    const uint64 row = bench.Row(ViewportCategory, "sizeMultiplier");
    REQUIRE(bench.CanReset(row));
    bench.Source().OnResetToDefault(row);
    CHECK(bench.Goal(0).preview.sizeMultiplier == IkRigGoalPreview{}.sizeMultiplier);
}

TEST(EditorAnimation_IkRigDetails_ChooseTheBoneOfAGoal) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const SharedPtr<ui::Element> cell = bench.Cell(bench.Row(GoalCategory, "bone"));
    ui::SearchableComboBox* const box = Part<ui::SearchableComboBox>(cell);
    REQUIRE(box != nullptr && box->IsEnabled());
    // 메시의 본 모두다.
    REQUIRE(box->OptionCount() == sizeof(MannequinBones) / sizeof(MannequinBones[0]));
    CHECK(box->OptionAt(8) == "hand_l");

    // 메시에 없는 본을 적으면 맨 앞에 보인다.
    REQUIRE(bench.rig.Edits().SetGoalBone(bench.rig.left, bench.rig.Intern("tail")));
    bench.Frame();
    REQUIRE(box->OptionCount() == sizeof(MannequinBones) / sizeof(MannequinBones[0]) + 1);
    CHECK(box->OptionAt(0) == "tail");
}

TEST(EditorAnimation_IkRigDetails_RenameFollowsTheNewName) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const auto renamed = bench.rig.Edits().RenameGoal(bench.rig.left, "grip");
    REQUIRE(renamed);
    bench.Frame();
    CHECK(bench.details->Shown() == IkRigDetails::View::Goals);
    const SharedPtr<ui::Element> cell = bench.Cell(bench.Row(GoalCategory, "positionAlpha"));
    REQUIRE(cell && Enter(cell.Get(), 0.5));
    CHECK(bench.Goal(0).name == renamed.Value() && bench.Goal(0).preview.positionAlpha == 0.5f);
}

TEST(EditorAnimation_IkRigDetails_MoveBetweenTheRigASolverAndItsSettings) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    bench.Frame();
    REQUIRE(bench.state.Selection().SetSolvers(Span<const ObjectHandle>(&bench.rig.solver, 1)));
    bench.Frame();
    CHECK(bench.details->Shown() == IkRigDetails::View::Solvers);
    CHECK(bench.Category(GoalCategory) == 0);

    const IkRigItem settings[] = {
        {.kind = IkRigItemKind::GoalSettings, .name = bench.rig.left, .solver = bench.rig.solver},
        {.kind = IkRigItemKind::GoalSettings, .name = bench.rig.right, .solver = bench.rig.solver}};
    REQUIRE(bench.state.Selection().SetItems(settings));
    bench.Frame();
    CHECK(bench.details->Shown() == IkRigDetails::View::GoalSettings);

    // 지우면 에셋으로 돌아온다.
    REQUIRE(bench.rig.Edits().RemoveSolvers(Span<const ObjectHandle>(&bench.rig.solver, 1)));
    bench.Frame();
    CHECK(bench.details->Shown() == IkRigDetails::View::Asset);
    CHECK(bench.Row("Preview Mesh", "previewMesh") != 0);
}

// ---- 변환 행 ----

// 칸은 본에서 벗어난 차이가 아니라 메시 공간의 자리를 보인다. 에셋에는 차이를 쓴다.
TEST(EditorAnimation_IkRigDetails_PlaceAGoalByNumber) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const uint64 row = bench.Row(TransformCategory, "Current/Location");
    const SharedPtr<ui::Element> cell = bench.Cell(row);
    REQUIRE(cell && IsNear(Number(cell.Get(), 2), HandHeight) && !bench.CanReset(row));

    const usize records = bench.Records();
    REQUIRE(Enter(cell.Get(), HandHeight + 10.0, 2));
    CHECK(bench.Moved(0).Equals(Vec3d(0.0, 0.0, 10.0), 1.0e-6));
    CHECK(bench.Moved(1) == Vec3d::Zero() && bench.Records() == records + 1);
    CHECK(bench.rig.History().NextUndoTitle() == "Set Goal Location");
    bench.Frame();
    CHECK(IsNear(Number(cell.Get(), 2), HandHeight + 10.0) && bench.CanReset(row));

    // 이미 그 값이면 기록이 없다.
    REQUIRE(Enter(cell.Get(), HandHeight + 10.0, 2));
    CHECK(bench.Records() == records + 1);

    bench.Source().OnResetToDefault(row);
    bench.Frame();
    CHECK(bench.Moved(0) == Vec3d::Zero() && IsNear(Number(cell.Get(), 2), HandHeight));
    CHECK(!bench.CanReset(row));
    REQUIRE(bench.rig.Undo());
    bench.Frame();
    CHECK(IsNear(Number(cell.Get(), 2), HandHeight + 10.0));
}

TEST(EditorAnimation_IkRigDetails_TurnAGoalByNumber) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const SharedPtr<ui::Element> cell =
        bench.Cell(bench.Row(TransformCategory, "Current/Rotation"));
    // 칸의 차례는 Roll, Pitch, Yaw다.
    REQUIRE(cell && Enter(cell.Get(), 30.0, 2));
    const Quatd expected = Rotator<double>(0.0, 30.0, 0.0).ToQuaternion();
    CHECK(AngularDistance(bench.Goal(0).preview.rotationOffset, expected) < 1.0e-6);
    CHECK(bench.Moved(0) == Vec3d::Zero());
    bench.Frame();
    CHECK(IsNear(Number(cell.Get(), 2), 30.0) && IsNear(Number(cell.Get(), 0), 0.0));

    // 목표에는 배율이 없다.
    const SharedPtr<ui::Element> scale = bench.Cell(bench.Row(TransformCategory, "Current/Scale"));
    REQUIRE(scale);
    CHECK(!scale->IsEnabled() && IsNear(Number(scale.Get()), 1.0));
}

TEST(EditorAnimation_IkRigDetails_PlaceTwoGoalsTogether) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    REQUIRE(Enter(bench.Cell(bench.Row(TransformCategory, "Current/Location")).Get(), 7.0, 1));
    const Name both[] = {bench.rig.left, bench.rig.right};
    REQUIRE(bench.SelectGoals(both));

    // 다른 값은 빈 칸이다. 함께 끌면 한 자리에 모이므로 끌 수 없다.
    const SharedPtr<ui::Element> cell =
        bench.Cell(bench.Row(TransformCategory, "Current/Location"));
    REQUIRE(cell && IsNear(Number(cell.Get(), 0), 0.0) && !Number(cell.Get(), 1).HasValue());
    CHECK(Part<ui::NumericEntryBox>(cell)->Spin() == nullptr);
    const usize records = bench.Records();
    REQUIRE(Enter(cell.Get(), 5.0));
    CHECK(bench.Records() == records + 1);
    CHECK(bench.Moved(0).Equals(Vec3d(5.0, 7.0, 0.0), 1.0e-6));
    CHECK(bench.Moved(1).Equals(Vec3d(5.0, 0.0, 0.0), 1.0e-6));
}

// 끄는 동안에는 에셋이 그대로고, 놓을 때 한 번 쓴다.
TEST(EditorAnimation_IkRigDetails_DragAGoalOnce) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const SharedPtr<ui::Element> cell =
        bench.Cell(bench.Row(TransformCategory, "Current/Location"));
    const usize records = bench.Records();
    REQUIRE(cell && bench.Grab(cell, 0) && bench.drag.IsActive());
    REQUIRE(bench.Pull(40.0f));
    bench.Frame();
    REQUIRE(bench.Pull(40.0f));
    const IkRigGoalOffset* const held = bench.drag.Find(bench.rig.left);
    REQUIRE(held != nullptr);
    const Vec3d pulled = held->position;
    CHECK(pulled.x > 0.0 && pulled.y == 0.0 && pulled.z == 0.0);
    CHECK(bench.Records() == records && bench.Moved(0) == Vec3d::Zero());

    REQUIRE(bench.Drop());
    CHECK(!bench.drag.IsActive() && bench.Records() == records + 1);
    CHECK(bench.Moved(0).Equals(pulled, 1.0e-6));
    bench.Frame();
    CHECK(bench.drag.Find(bench.rig.left) == nullptr);
    CHECK(IsNear(Number(cell.Get()), pulled.x));
}

// 끄는 동안 다른 곳에서 rig가 바뀌면 끌던 값을 쓰지 않는다.
TEST(EditorAnimation_IkRigDetails_DropADragWhenTheRigChanges) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const SharedPtr<ui::Element> cell =
        bench.Cell(bench.Row(TransformCategory, "Current/Location"));
    REQUIRE(cell && bench.Grab(cell, 0) && bench.Pull(40.0f));
    REQUIRE(bench.rig.Edits().RenameGoal(bench.rig.right, "other"));
    bench.Frame();
    CHECK(!bench.drag.IsActive() && bench.drag.Find(bench.rig.left) == nullptr);

    const usize records = bench.Records();
    REQUIRE(bench.Pull(40.0f) && bench.Drop());
    CHECK(bench.Records() == records && bench.Moved(0) == Vec3d::Zero());
}

// 고른 것이 바뀐 뒤에 온 값은 그 칸이 보이던 목표에 쓴다.
TEST(EditorAnimation_IkRigDetails_LateValueStaysWithItsGoal) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const SharedPtr<ui::Element> late =
        bench.Cell(bench.Row(TransformCategory, "Current/Location"));
    REQUIRE(late && bench.SelectGoal(bench.rig.right));
    REQUIRE(Enter(late.Get(), 4.0));
    CHECK(bench.Moved(0).x == 4.0 && bench.Moved(1) == Vec3d::Zero());
}

TEST(EditorAnimation_IkRigDetails_PasteTheTransformOfAGoal) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    REQUIRE(Enter(bench.Cell(bench.Row(TransformCategory, "Current/Location")).Get(), 6.0));
    REQUIRE(Enter(bench.Cell(bench.Row(TransformCategory, "Current/Rotation")).Get(), 45.0, 2));
    bench.Frame();
    uint64 group = bench.Row(TransformCategory, "Current");
    REQUIRE(bench.Source().CanCopy(group));
    bench.Source().OnCopy(group);

    REQUIRE(bench.SelectGoal(bench.rig.right));
    group = bench.Row(TransformCategory, "Current");
    REQUIRE(bench.Source().CanPaste(group));
    const usize records = bench.Records();
    bench.Source().OnPaste(group);
    CHECK(bench.Records() == records + 1 && bench.Moved(1).Equals(Vec3d(6.0, 0.0, 0.0), 1.0e-3));
    CHECK(AngularDistance(bench.Goal(1).preview.rotationOffset,
                          bench.Goal(0).preview.rotationOffset) < 1.0e-4);
    CHECK(!bench.Source().CanPaste(bench.Row(TransformCategory, "Current/Scale")));
}

// 본이 메시에 없으면 자리를 모른다.
TEST(EditorAnimation_IkRigDetails_BlankTheTransformOfALostBone) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    const SharedPtr<ui::Element> cell =
        bench.Cell(bench.Row(TransformCategory, "Current/Location"));
    REQUIRE(cell && cell->IsEnabled());
    REQUIRE(bench.rig.Edits().SetGoalBone(bench.rig.left, bench.rig.Intern("tail")));
    bench.Frame();
    CHECK(!cell->IsEnabled() && !Number(cell.Get(), 2).HasValue());
}

// 기준 자세는 처음에 감춰져 있고, 고른 것은 다른 것을 골라도 남는다.
TEST(EditorAnimation_IkRigDetails_ChooseTheShownPoses) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectGoal(bench.rig.left));
    CHECK(bench.Row(TransformCategory, "Current/Location") != 0);
    CHECK(bench.Row(TransformCategory, "Reference/Location") == 0);
    const SharedPtr<ui::Element> cell = bench.Cell(bench.Row(TransformCategory, "TransformType"));
    const SharedPtr<ui::SegmentedControl> choice = bench.details->Transforms()->PoseChoice();
    REQUIRE(cell && choice && Press(choice->Segment(1)));
    REQUIRE(bench.SelectGoal(bench.rig.right));
    CHECK(bench.details->Transforms()->IsShown(Pose::Current));
    const uint64 row = bench.Row(TransformCategory, "Reference/Location");
    const SharedPtr<ui::Element> reference = bench.Cell(row);
    REQUIRE(reference && IsNear(Number(reference.Get(), 2), HandHeight));
    CHECK(!reference->IsEnabled() && !bench.Source().CanPaste(row) && bench.Source().CanCopy(row));
}

// 본은 읽기만 한다. 처음은 부모에서 본 값이고, 행마다 메시 공간으로 바꾼다.
TEST(EditorAnimation_IkRigDetails_ReadTheTransformOfABone) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SelectBone("hand_l"));
    CHECK(bench.details->Shown() == IkRigDetails::View::Bones);
    const SharedPtr<ui::Element> name = bench.Cell(bench.Row("Selection", "SelectedBone"));
    REQUIRE(name && Part<ui::EditableTextBox>(name) != nullptr);
    CHECK(Part<ui::EditableTextBox>(name)->Editor().GetText() == "hand_l");
    CHECK(!Part<ui::EditableTextBox>(name)->IsEnabled());

    const uint64 row = bench.Row(TransformCategory, "Current/Location");
    const SharedPtr<ui::Element> cell = bench.Cell(row);
    const SharedPtr<ui::Element> space = bench.Extension(row);
    REQUIRE(cell && space && IsNear(Number(cell.Get(), 2), 10.0));
    CHECK(!cell->IsEnabled() && !bench.Source().CanPaste(row) && !bench.CanReset(row));
    REQUIRE(Press(Part<ui::Button>(space)));
    CHECK(IsNear(Number(cell.Get(), 2), HandHeight));
    const IkRigTransformRows& rows = *bench.details->Transforms();
    CHECK(rows.IsWorld(Pose::Current, ui::TransformRow::Location));
    CHECK(!rows.IsWorld(Pose::Current, ui::TransformRow::Rotation));
    CHECK(!rows.IsWorld(Pose::Reference, ui::TransformRow::Location));

    // 보이는 캐릭터의 자세가 있으면 그것이다.
    bench.details->Transforms()->SetReadBone(
        IkRigTransformRows::ReadBone::CreateLambda([](Name) noexcept {
            return Optional<Transform>(
                Transform(Quatd::Identity(), Vec3d(1.0, 2.0, 3.0), Vec3d::One()));
        }));
    bench.Frame();
    CHECK(IsNear(Number(cell.Get(), 0), 1.0) && IsNear(Number(cell.Get(), 2), 3.0));
}

} // namespace rocks::editor
