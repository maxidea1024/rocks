#include "../Private/Rig/IkRigState.h"
#include "IkRigEditsTestBench.h"

// IK Rig 창의 탭들이 함께 보는 상태의 시험이다(Docs/Design/IkRig 6.6절).
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;

struct StateBench : RigBench {
    StateBench() noexcept : state(env.allocator, TextContextSnapshot::Source()) {
        ready = ready && state.Start(Args()).IsOk();
    }

    ~StateBench() noexcept {
        state.Release();
    }

    IkRigState state;
};

} // namespace

TEST(EditorAnimation_IkRigState_ReadsAgainOnlyWhenTheAssetChanges) {
    StateBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.state.Update());
    CHECK(bench.state.CanEdit());
    CHECK(bench.state.Snapshot().goals.IsEmpty());

    const Name goal = bench.AddGoal("hand", "hand_l");
    CHECK(bench.state.Update());
    CHECK(!bench.state.Update());
    REQUIRE(bench.state.Snapshot().goals.Size() == 1);
    CHECK(bench.state.Snapshot().goals[0] == goal);
    REQUIRE(bench.Undo());
    CHECK(bench.state.Update());
    CHECK(bench.state.Snapshot().goals.IsEmpty());
}

TEST(EditorAnimation_IkRigState_OpeningAMessageSelectsWhatItIsAbout) {
    StateBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle solver = bench.AddSolver<LimbIkSolverDefinition>();
    const Name goal = bench.AddGoal("hand", "hand_l");
    REQUIRE(bench.state.Update());
    IkRigMessages& messages = bench.state.Messages();
    REQUIRE(messages.Count() == bench.state.Issues().Size());
    bool hasGoal = false;
    bool hasSolver = false;
    for (usize index = 0; index < messages.Count(); ++index) {
        if (!messages.CanOpen(index)) {
            continue;
        }

        messages.Open(index);
        const IkRigSelection& selection = bench.state.Selection();
        if (selection.Focus() == IkRigFocus::Items) {
            hasGoal = selection.IsSelected({.kind = IkRigItemKind::Goal, .name = goal});
        } else if (selection.Focus() == IkRigFocus::Solvers) {
            hasSolver = selection.Solvers().Size() == 1 && selection.Solvers()[0] == solver;
        }
    }

    // 목표는 이은 솔버가 없고, 솔버는 본과 목표가 없다.
    CHECK(hasGoal);
    CHECK(hasSolver);
}

TEST(EditorAnimation_IkRigState_StopsReadingAfterRelease) {
    StateBench bench;
    REQUIRE(bench.ready);
    bench.state.Release();
    (void)bench.AddGoal("hand", "hand_l");
    CHECK(!bench.state.Update());
    CHECK(!bench.state.CanEdit());
}

} // namespace rocks::editor
