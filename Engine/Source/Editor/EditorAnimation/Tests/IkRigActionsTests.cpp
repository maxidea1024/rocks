#include "../Private/Rig/IkRigActions.h"
#include "../Private/Rig/IkRigState.h"
#include "IkRigMeshTestSupport.h"

// IK Rig 창 툴바의 일의 시험이다(Docs/Design/IkRig 6.5절).
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;

struct ActionsBench : RigBench {
    ActionsBench() noexcept
        : state(env.allocator, TextContextSnapshot::Source()), edits(Args()),
          actions(env.allocator) {
        if (!ready) {
            return;
        }

        ready = state.Start(Args()).IsOk();
        actions.Start({.state = &state,
                       .edits = &edits,
                       .notify = IkRigActions::NoticeHandler::CreateLambda(
                           [this](const IkRigNotice& notice) noexcept {
                               ++notices;
                               isFailure = notice.isFailure;
                               text = notice.text.Clone();
                           })});
    }

    ~ActionsBench() noexcept {
        actions.Release();
        state.Release();
    }

    // 메시를 적고 상태가 그 본을 읽게 한다.
    bool Use(Span<const TestBone> bones) noexcept {
        return UseRigMesh(*this, bones) && state.Update() && state.Mesh();
    }

    IkRigState state;
    IkRigEdits edits;
    IkRigActions actions;
    Text text;
    int32 notices = 0;
    bool isFailure = false;
};

} // namespace

TEST(EditorAnimation_IkRigActions_SayThatTheMeshIsMissing) {
    ActionsBench bench;
    REQUIRE(bench.ready && bench.actions.CanEdit());
    const usize steps = bench.History().UndoCount();
    bench.actions.CreateChains();
    CHECK(bench.notices == 1 && bench.isFailure);
    CHECK(bench.text.SourcePattern() == "No mesh to auto-characterize. Operation cancelled.");
    bench.actions.CreateIk();
    CHECK(bench.notices == 2 && bench.isFailure);
    CHECK(bench.text.SourcePattern() == "No mesh to create IK for. Auto FBIK skipped.");
    CHECK(bench.History().UndoCount() == steps);
}

TEST(EditorAnimation_IkRigActions_LeaveAnUnknownSkeletonAlone) {
    ActionsBench bench;
    REQUIRE(bench.ready && bench.Use(UnknownBones));
    const usize steps = bench.History().UndoCount();
    bench.actions.CreateChains();
    CHECK(bench.isFailure);
    CHECK(bench.text.SourcePattern() ==
          "No matching skeletal template found. Characterization skipped.");
    bench.actions.CreateIk();
    CHECK(bench.isFailure);
    CHECK(bench.text.SourcePattern() == "Unknown skeleton type. Auto FBIK skipped.");
    CHECK(bench.Rig().chains.IsEmpty() && bench.Rig().solvers.IsEmpty());
    CHECK(bench.History().UndoCount() == steps);
}

TEST(EditorAnimation_IkRigActions_SetUpAKnownSkeleton) {
    ActionsBench bench;
    REQUIRE(bench.ready && bench.Use(MannequinBones));
    const usize steps = bench.History().UndoCount();
    bench.actions.CreateChains();
    REQUIRE(bench.notices == 1);
    CHECK(!bench.isFailure);
    CHECK(!bench.Rig().chains.IsEmpty());
    CHECK(bench.Rig().pelvisBone == bench.Intern("pelvis"));
    CHECK(bench.History().UndoCount() == steps + 1);

    bench.actions.CreateIk();
    CHECK(bench.notices == 2 && !bench.isFailure);
    CHECK(bench.text.SourcePattern() == "Auto FBIK Successfully Setup.");
    CHECK(bench.Rig().solvers.Size() == 1 && !bench.Rig().goals.IsEmpty());
    CHECK(bench.History().UndoCount() == steps + 2);

    // 메시에 없는 손가락을 Output Log에 적는다.
    REQUIRE(bench.state.Update());
    CHECK(bench.state.Messages().Count() > bench.state.Messages().IssueCount());
}

TEST(EditorAnimation_IkRigActions_IkWithoutChainsPointsAtTheOutputLog) {
    ActionsBench bench;
    REQUIRE(bench.ready && bench.Use(MannequinBones));
    bench.actions.CreateIk();
    CHECK(bench.isFailure);
    CHECK(bench.text.SourcePattern() == "Missing retarget chains. Auto FBIK did not find all "
                                        "expected chains. See output.");
    CHECK(bench.Rig().chains.IsEmpty() && bench.Rig().solvers.Size() == 1);
    CHECK(!bench.Rig().goals.IsEmpty());
}

TEST(EditorAnimation_IkRigActions_ShowTheAssetUntilSomethingIsSelected) {
    ActionsBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle solver = bench.AddSolver<LimbIkSolverDefinition>();
    REQUIRE(bench.state.Update());
    CHECK(bench.actions.IsAssetShown());
    REQUIRE(bench.state.Selection().SetSolvers(Span<const ObjectHandle>(&solver, 1)));
    CHECK(!bench.actions.IsAssetShown());
    bench.actions.ShowAsset();
    CHECK(bench.actions.IsAssetShown());
    bench.actions.Release();
    CHECK(!bench.actions.IsAssetShown() && !bench.actions.CanEdit());
}

} // namespace rocks::editor
