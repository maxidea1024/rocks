#include "../Private/Rig/IkRigSelection.h"
#include "../Private/Rig/IkRigSnapshot.h"
#include "IkRigEditsTestBench.h"

// IK Rig 창의 탭들이 함께 쓰는 고른 것의 시험이다(Docs/Design/IkRig 6.9–6.11절).
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;

struct SelectionBench : RigBench {
    SelectionBench() noexcept : selection(env.allocator), snapshot(env.allocator) {
        if (!ready) {
            return;
        }

        solver = AddSolver<FullBodyIkSolverDefinition>();
        hand = AddGoal("hand", "hand_l", Span<const ObjectHandle>(&solver, 1));
        foot = AddGoal("foot", "foot_l", Span<const ObjectHandle>(&solver, 1));
        Follow();
    }

    void Follow() noexcept {
        CHECK(snapshot.Read(Packages(), Asset(RigId)));
        selection.Follow(snapshot);
    }

    IkRigItem Goal(Name name) const noexcept {
        return {.kind = IkRigItemKind::Goal, .name = name};
    }

    IkRigItem GoalSettings(Name name) const noexcept {
        return {.kind = IkRigItemKind::GoalSettings, .name = name, .solver = solver};
    }

    IkRigSelection selection;
    IkRigSnapshot snapshot;
    ObjectHandle solver;
    Name hand;
    Name foot;
};

} // namespace

TEST(EditorAnimation_IkRigSnapshot_ReadsWhatSolversUse) {
    SelectionBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle limb = bench.AddSolver<LimbIkSolverDefinition>();
    REQUIRE(bench.Edits().ConnectGoals(Span<const Name>(&bench.hand, 1),
                                       Span<const ObjectHandle>(&limb, 1)));
    REQUIRE(bench.Edits().SetSolverEnabled(limb, false));
    bench.Follow();
    REQUIRE(bench.snapshot.solvers.Size() == 2);
    const IkRigSolverSnapshot& body = bench.snapshot.solvers[0];
    CHECK(body.type == ObjectTypeIdOf<FullBodyIkSolverDefinition>());
    CHECK(body.isEnabled);
    CHECK(body.hasBoneSettings);
    CHECK(body.takesGoals);
    CHECK(body.goals.Size() == 2);
    CHECK(body.goalSettings.Size() == 2);
    const IkRigSolverSnapshot& arm = bench.snapshot.solvers[1];
    CHECK(!arm.isEnabled);
    CHECK(!arm.hasBoneSettings);
    REQUIRE(arm.goals.Size() == 1);
    CHECK(arm.goals[0] == bench.hand);
    CHECK(arm.goalSettings.IsEmpty());
    CHECK(bench.snapshot.goalBones[1] == bench.Intern("foot_l"));
}

TEST(EditorAnimation_IkRigSelection_TheThreeListsAreSeparate) {
    SelectionBench bench;
    REQUIRE(bench.ready);
    IkRigSelection& selection = bench.selection;
    CHECK(selection.Focus() == IkRigFocus::Asset);
    REQUIRE(selection.SetSolvers(Span<const ObjectHandle>(&bench.solver, 1)));
    CHECK(selection.Focus() == IkRigFocus::Solvers);
    REQUIRE(selection.ToggleItem(bench.Goal(bench.hand)));
    CHECK(selection.Focus() == IkRigFocus::Items);
    CHECK(selection.Solvers().Size() == 1);

    // 같은 것을 다시 고르면 바뀐 것이 없다.
    const uint64 revision = selection.Revision();
    const IkRigItem goal = bench.Goal(bench.hand);
    REQUIRE(selection.SetItems(Span<const IkRigItem>(&goal, 1)));
    CHECK(selection.Revision() == revision);

    REQUIRE(selection.ToggleItem(goal));
    CHECK(selection.Items().IsEmpty());
    CHECK(selection.Focus() == IkRigFocus::Asset);
    CHECK(selection.Solvers().Size() == 1);
}

TEST(EditorAnimation_IkRigSelection_DetailsShowOnlyTheFirstKind) {
    SelectionBench bench;
    REQUIRE(bench.ready);
    const IkRigItem items[] = {bench.GoalSettings(bench.hand), bench.Goal(bench.hand),
                               bench.GoalSettings(bench.foot), bench.GoalSettings(bench.hand)};
    REQUIRE(bench.selection.SetItems(items));
    CHECK(bench.selection.Items().Size() == 3);
    const Array<IkRigItem> shown = bench.selection.ShownItems();
    REQUIRE(shown.Size() == 2);
    CHECK(shown[0] == items[0]);
    CHECK(shown[1] == items[2]);
    CHECK(bench.selection.Names(IkRigItemKind::Goal).Size() == 1);
    CHECK(bench.selection.Settings(IkRigItemKind::GoalSettings).Size() == 2);
}

TEST(EditorAnimation_IkRigSelection_FollowsRenamesAndTheirUndo) {
    SelectionBench bench;
    REQUIRE(bench.ready);
    const IkRigItem items[] = {bench.Goal(bench.hand), bench.GoalSettings(bench.hand)};
    REQUIRE(bench.selection.SetItems(items));
    const auto renamed = bench.Edits().RenameGoal(bench.hand, "grip");
    REQUIRE(renamed);
    bench.Follow();
    REQUIRE(bench.selection.Items().Size() == 2);
    CHECK(bench.selection.IsSelected(bench.Goal(renamed.Value())));
    CHECK(bench.selection.IsSelected(bench.GoalSettings(renamed.Value())));
    REQUIRE(bench.Undo());
    bench.Follow();
    CHECK(bench.selection.IsSelected(bench.Goal(bench.hand)));
    CHECK(bench.selection.IsSelected(bench.GoalSettings(bench.hand)));
}

TEST(EditorAnimation_IkRigSelection_DropsOnlyWhatIsGone) {
    SelectionBench bench;
    REQUIRE(bench.ready);
    const IkRigItem bone{.kind = IkRigItemKind::Bone, .name = bench.Intern("spine_01")};
    const IkRigItem items[] = {bone, bench.Goal(bench.hand), bench.Goal(bench.foot),
                               bench.GoalSettings(bench.foot)};
    REQUIRE(bench.selection.SetItems(items));
    REQUIRE(bench.Edits().DisconnectGoals(Span<const Name>(&bench.foot, 1),
                                          Span<const ObjectHandle>(&bench.solver, 1)));
    bench.Follow();
    CHECK(bench.selection.Items().Size() == 3);
    REQUIRE(bench.Edits().Remove({.goals = Span<const Name>(&bench.hand, 1)}));
    bench.Follow();
    REQUIRE(bench.selection.Items().Size() == 2);
    CHECK(bench.selection.IsSelected(bone));
    CHECK(bench.selection.IsSelected(bench.Goal(bench.foot)));

    REQUIRE(bench.selection.SetSolvers(Span<const ObjectHandle>(&bench.solver, 1)));
    REQUIRE(bench.Edits().RemoveSolvers(Span<const ObjectHandle>(&bench.solver, 1)));
    bench.Follow();
    CHECK(bench.selection.Solvers().IsEmpty());
    CHECK(bench.selection.Focus() == IkRigFocus::Asset);
}

} // namespace rocks::editor
