#include "../Private/Details/AnimationCells.h"
#include "../Private/Rig/IkRigDetails.h"
#include "../Private/Rig/IkRigState.h"
#include "AnimationBlendWindowTestBench.h"
#include "IkRigMeshTestSupport.h"
#include "InspectorRowsTestSupport.h"

#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/Controls/SearchableComboBox.h>

// IK Rig 창의 세부 창 시험이다(Docs/Design/IkRig 6.11절). 진짜 속성 화면에 배치를 건다.
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;
using namespace inspector_rows_test_support;
using animation_blend_grid_test_support::GridBenchBase;
using animation_blend_window_test_support::BlendWindowBench;

constexpr StringView GoalCategory = "Goal Settings";
constexpr StringView ViewportCategory = "Viewport Goal Settings";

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
          cells(rig.env.allocator), editors(rig.env.allocator) {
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
        cells.Clear();
        state.Release();
    }

    bool Open() noexcept {
        Allocator& memory = rig.env.allocator;
        auto made = SharedPtr<IkRigDetails>::TryMake(memory, memory);
        auto shown = SharedPtr<InspectorView>::TryMake(
            screen.allocator, screen.allocator, screen.MakeShaper(), BlendWindowBench::Clipboard());
        if (!made || !shown ||
            !made.Value()->Start({.state = &state,
                                  .edits = &rig.rigEdits,
                                  .cells = &cells,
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

    const IkRigGoal& Goal(usize index) noexcept {
        return rig.Rig().goals[index];
    }

    RigScene rig;
    GridBenchBase screen;
    IkRigState state;
    AnimationCells cells;
    InspectorValueEditors editors;
    SharedPtr<IkRigDetails> details;
    AssetDetailsContent content;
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

} // namespace rocks::editor
