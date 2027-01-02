#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigHierarchyTestBench.h"

#include <UiFramework/Controls/TextComboBox.h>

#include <Base/InitializerList.h>

// 새 목표, 새 사슬, 반대쪽 사슬을 묻고 만드는 일의 시험이다(Docs/Design/IkRig 6.10절).
namespace ik_rig_add_task_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::ik_rig_hierarchy_test_support;

namespace {

struct AddBench : HierarchyBench {
    bool AddChain(StringView name, StringView start, StringView end, Name goal = {}) noexcept {
        const IkRigChainRequest chain{
            .name = name, .startBone = rig.Intern(start), .endBone = rig.Intern(end), .goal = goal};
        Array<Name> made(rig.env.allocator);
        return rig.Edits().AddChains({&chain, 1}, {}, made) && Frame();
    }

    // 기준 자세를 좌우로 벌린다. 시험 메시의 본은 모두 한 줄에 있다.
    bool SpreadLimbs() noexcept {
        constexpr double Side = 20.0;
        return rig.Change<SkeletalMesh>(rig.Asset(RigMeshId), [&](SkeletalMesh& mesh) noexcept {
            Array<Transform>& pose = mesh.bones.referencePose;
            for (const StringView bone : {"clavicle_l", "thigh_l", "clavicle_r", "thigh_r"}) {
                usize index = 0;
                while (MannequinBones[index].name != bone) {
                    ++index;
                }

                const double x = bone.EndsWith("_l") ? Side : -Side;
                pose[index] = Transform(Quatd::Identity(), Vec3d(x, 0.0, 10.0), Vec3d::One());
            }

            return true;
        }) && Frame();
    }

    void Mirror(StringView chain) noexcept {
        const Name name = rig.Intern(chain);
        add.MirrorChains({&name, 1});
    }
};

} // namespace

TEST(EditorAnimation_IkRigAdd_TheFirstGoalAsksForASolver) {
    AddBench bench;
    REQUIRE(bench.ready && bench.PickBone("hand_l"));
    const usize steps = bench.Steps();
    bench.add.AddGoals();
    REQUIRE(bench.add.IsAsking() && bench.add.Question().SolverBox() != nullptr);
    // 묻는 동안 다시 불러도 물음은 하나다.
    bench.add.AddGoals();
    CHECK(bench.modals->opened == 1 && bench.Steps() == steps);
    REQUIRE(bench.Answer(IkRigAddSolverButton));
    CHECK(!bench.add.IsAsking());
    // 솔버와 목표가 기록 하나다.
    CHECK(bench.Steps() == steps + 1);
    const IkRigSnapshot& rig = bench.state.Snapshot();
    REQUIRE(rig.solvers.Size() == 1 && rig.goals.Size() == 1);
    CHECK(rig.goals[0] == bench.rig.Intern("hand_l_Goal"));
    CHECK(rig.goalBones[0] == bench.rig.Intern("hand_l"));
    CHECK(rig.solvers[0].goals.Contains(rig.goals[0]));
    // 새 솔버와 새 목표를 고른다.
    const IkRigSelection& selection = bench.state.Selection();
    REQUIRE(selection.Solvers().Size() == 1 && selection.Items().Size() == 1);
    CHECK(selection.Solvers()[0] == rig.solvers[0].object);
    CHECK(selection.Items()[0] == bench.Goal("hand_l_Goal"));
}

TEST(EditorAnimation_IkRigAdd_SkippingTheSolverStillAddsTheGoal) {
    AddBench bench;
    REQUIRE(bench.ready && bench.PickBone("hand_l"));
    bench.add.AddGoals();
    REQUIRE(bench.Answer(IkRigAddSolverButton + 1));
    CHECK(bench.state.Snapshot().solvers.IsEmpty() && bench.state.Snapshot().goals.Size() == 1);
}

TEST(EditorAnimation_IkRigAdd_ClosingTheSolverQuestionAddsNothing) {
    AddBench bench;
    REQUIRE(bench.ready && bench.PickBone("hand_l"));
    const usize steps = bench.Steps();
    bench.add.AddGoals();
    REQUIRE(bench.Dismiss());
    CHECK(!bench.add.IsAsking() && bench.Steps() == steps);
    CHECK(bench.state.Snapshot().goals.IsEmpty());
}

TEST(EditorAnimation_IkRigAdd_AGoalIsOfferedToTheChainThatEndsThere) {
    AddBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle solver = bench.rig.AddSolver<FullBodyIkSolverDefinition>();
    REQUIRE(bench.AddChain("LeftArm", "upperarm_l", "hand_l") &&
            bench.AddChain("RightArm", "upperarm_r", "hand_r") && bench.PickSolver(solver));
    const IkRigItem hands[] = {bench.Bone("hand_l"), bench.Bone("hand_r")};
    REQUIRE(bench.Pick(hands));
    const usize steps = bench.Steps();
    bench.add.AddGoals();
    // 왼팔에는 적고 오른팔에는 적지 않는다.
    REQUIRE(bench.Answer(IkRigAssignGoalButton) && bench.add.IsAsking());
    REQUIRE(bench.Answer(IkRigAssignGoalButton + 1) && !bench.add.IsAsking());
    CHECK(bench.Steps() == steps + 1);
    const IkRigSnapshot& rig = bench.state.Snapshot();
    REQUIRE(rig.goals.Size() == 2 && rig.chains.Size() == 2);
    CHECK(rig.chainGoals[0] == bench.rig.Intern("hand_l_Goal") && rig.chainGoals[1].IsNone());
    CHECK(rig.solvers[0].goals.Size() == 2);
}

TEST(EditorAnimation_IkRigAdd_AChainCanBeMadeWithItsGoal) {
    AddBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle solver = bench.rig.AddSolver<FullBodyIkSolverDefinition>();
    const IkRigItem arm[] = {bench.Bone("upperarm_l"), bench.Bone("lowerarm_l"),
                             bench.Bone("hand_l")};
    REQUIRE(bench.Frame() && bench.PickSolver(solver) && bench.Pick(arm));
    const usize steps = bench.Steps();
    bench.add.AddChains();
    REQUIRE(bench.add.IsAsking() && bench.add.Question().NameBox() != nullptr);
    REQUIRE(bench.Type(bench.add.Question().NameBox(), "MyArm"));
    REQUIRE(bench.Answer(IkRigAddChainWithGoalButton) && !bench.add.IsAsking());
    CHECK(bench.Steps() == steps + 1);
    const IkRigSnapshot& rig = bench.state.Snapshot();
    REQUIRE(rig.chains.Size() == 1 && rig.goals.Size() == 1);
    CHECK(rig.chains[0] == bench.rig.Intern("MyArm"));
    CHECK(rig.chainStartBones[0] == bench.rig.Intern("upperarm_l"));
    CHECK(rig.chainEndBones[0] == bench.rig.Intern("hand_l"));
    CHECK(rig.chainGoals[0] == rig.goals[0] && rig.goals[0] == bench.rig.Intern("MyArm_Goal"));
    CHECK(rig.solvers[0].goals.Contains(rig.goals[0]));
    // 고른 것은 그대로다.
    CHECK(bench.state.Selection().Items().Size() == 3);
}

TEST(EditorAnimation_IkRigAdd_ACancelledChainIsLeftOut) {
    AddBench bench;
    REQUIRE(bench.ready);
    const IkRigItem arms[] = {bench.Bone("upperarm_l"), bench.Bone("lowerarm_l"),
                              bench.Bone("upperarm_r"), bench.Bone("lowerarm_r")};
    REQUIRE(bench.Pick(arms));
    bench.add.AddChains();
    REQUIRE(bench.Answer(IkRigAddChainWithGoalButton + 1) && bench.add.IsAsking());
    REQUIRE(bench.Answer(IkRigAddChainButton) && !bench.add.IsAsking());
    const IkRigSnapshot& rig = bench.state.Snapshot();
    REQUIRE(rig.chains.Size() == 1);
    CHECK(rig.chainGoals[0].IsNone() && rig.goals.IsEmpty());
}

TEST(EditorAnimation_IkRigAdd_NoBonesAskForAnEmptyChain) {
    AddBench bench;
    REQUIRE(bench.ready && bench.Frame());
    bench.add.AddChains();
    REQUIRE(bench.add.IsAsking() && bench.add.Question().ChainName() == "NewRetargetChain");
    REQUIRE(bench.Answer(IkRigAddChainButton));
    const IkRigSnapshot& rig = bench.state.Snapshot();
    REQUIRE(rig.chains.Size() == 1);
    CHECK(rig.chainStartBones[0].IsNone() && rig.chainEndBones[0].IsNone());
}

TEST(EditorAnimation_IkRigAdd_AMirroredChainFollowsTheOtherSide) {
    AddBench bench;
    REQUIRE(bench.ready && bench.SpreadLimbs());
    const ObjectHandle body = bench.rig.AddSolver<FullBodyIkSolverDefinition>();
    const ObjectHandle limb = bench.rig.AddSolver<LimbIkSolverDefinition>();
    const Name goal = bench.rig.AddGoal("hand_l_Goal", "hand_l", {&body, 1});
    REQUIRE(bench.rig.Edits().ConnectGoals({&goal, 1}, {&limb, 1}));
    REQUIRE(bench.AddChain("LeftArm", "upperarm_l", "hand_l", goal));
    const usize steps = bench.Steps();
    bench.Mirror("LeftArm");
    REQUIRE(bench.add.IsAsking());
    REQUIRE(bench.Answer(IkRigAddChainWithGoalButton) && !bench.add.IsAsking());
    CHECK(bench.Steps() == steps + 1);
    const IkRigSnapshot& rig = bench.state.Snapshot();
    REQUIRE(rig.chains.Size() == 2 && rig.goals.Size() == 2);
    CHECK(rig.chains[1] == bench.rig.Intern("RightArm"));
    CHECK(rig.chainStartBones[1] == bench.rig.Intern("upperarm_r"));
    CHECK(rig.chainEndBones[1] == bench.rig.Intern("hand_r"));
    // 여럿을 잇는 솔버에만 잇고, 하나뿐인 솔버는 알린다.
    CHECK(rig.solvers[0].goals.Contains(rig.chainGoals[1]));
    CHECK(!rig.solvers[1].goals.Contains(rig.chainGoals[1]) && bench.notices == 1);
}

TEST(EditorAnimation_IkRigAdd_AMirroredChainWithoutASideIsNamedByItsBones) {
    AddBench bench;
    REQUIRE(bench.ready && bench.SpreadLimbs() && bench.AddChain("Reach", "upperarm_l", "hand_l"));
    bench.Mirror("Reach");
    REQUIRE(bench.add.IsAsking());
    CHECK(bench.add.Question().ChainName() == "RightArm");
}

TEST(EditorAnimation_IkRigAdd_ACentralChainHasNoOtherSide) {
    AddBench bench;
    REQUIRE(bench.ready && bench.AddChain("Spine", "spine_01", "spine_03"));
    bench.Mirror("Spine");
    CHECK(!bench.add.IsAsking() && bench.notices == 1);
}

TEST(EditorAnimation_IkRigAdd_ReleaseClosesTheQuestion) {
    AddBench bench;
    REQUIRE(bench.ready && bench.PickBone("hand_l"));
    bench.add.AddGoals();
    REQUIRE(bench.add.IsAsking());
    bench.add.Release();
    CHECK(!bench.add.IsAsking() && !bench.modals->isOpen);
    bench.add.AddGoals();
    bench.add.AddChains();
    CHECK(!bench.add.IsAsking());
    REQUIRE(bench.Frame());
    CHECK(bench.state.Snapshot().goals.IsEmpty());
}

} // namespace ik_rig_add_task_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
