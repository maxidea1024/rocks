#include "IkRigEditsTestBench.h"

#include <IkRigTools/RigTemplateMatch.h>

// IK Rig 창의 편집 시험이다(Docs/Design/IkRig 6.15절).
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;

Span<const ObjectHandle> One(const ObjectHandle& solver) noexcept {
    return Span<const ObjectHandle>(&solver, 1);
}

Span<const Name> One(const Name& name) noexcept {
    return Span<const Name>(&name, 1);
}

} // namespace

TEST(EditorAnimation_IkRigEdits_ANewGoalJoinsItsSolversInOneStep) {
    RigBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle limb = bench.AddSolver<LimbIkSolverDefinition>();
    const ObjectHandle body = bench.AddSolver<FullBodyIkSolverDefinition>();
    const ObjectHandle solvers[] = {limb, body};
    const usize steps = bench.History().UndoCount();
    const Name goal = bench.AddGoal("hand_l_Goal", "hand_l", solvers);
    REQUIRE(bench.Rig().goals.Size() == 1);
    CHECK(bench.Rig().goals[0].name == goal);
    CHECK(bench.Get<LimbIkSolverDefinition>(limb).settings.goal == goal);
    CHECK(bench.Get<LimbIkSolverDefinition>(limb).settings.endBone == bench.Intern("hand_l"));
    REQUIRE(bench.Get<FullBodyIkSolverDefinition>(body).settings.goals.Size() == 1);
    CHECK(bench.History().UndoCount() == steps + 1);

    REQUIRE(bench.Undo());
    CHECK(bench.Rig().goals.IsEmpty());
    CHECK(bench.Get<LimbIkSolverDefinition>(limb).settings.goal.IsNone());
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.goals.IsEmpty());
    REQUIRE(bench.Redo());
    CHECK(bench.Rig().goals.Size() == 1);
    CHECK(bench.Get<LimbIkSolverDefinition>(limb).settings.goal == goal);
}

TEST(EditorAnimation_IkRigEdits_RenamingAGoalReachesChainsAndSolvers) {
    RigBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle body = bench.AddSolver<FullBodyIkSolverDefinition>();
    const Name goal = bench.AddGoal("hand", "hand_l", One(body));
    Array<Name> chains(bench.env.allocator);
    const IkRigChainRequest chain{.name = "LeftArm",
                                  .startBone = bench.Intern("upperarm_l"),
                                  .endBone = bench.Intern("hand_l"),
                                  .goal = goal};
    REQUIRE(bench.Edits().AddChains(Span<const IkRigChainRequest>(&chain, 1), {}, chains));

    const auto renamed = bench.Edits().RenameGoal(goal, "grip");
    REQUIRE(renamed);
    CHECK(bench.Rig().goals[0].name == renamed.Value());
    CHECK(bench.Rig().chains[0].goal == renamed.Value());
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.goals[0].goal == renamed.Value());

    REQUIRE(bench.Undo());
    CHECK(bench.Rig().goals[0].name == goal);
    CHECK(bench.Rig().chains[0].goal == goal);
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.goals[0].goal == goal);

    // 같은 이름이면 단계가 남지 않는다.
    const usize steps = bench.History().UndoCount();
    CHECK(bench.Edits().RenameGoal(goal, "hand"));
    CHECK(bench.History().UndoCount() == steps);
}

TEST(EditorAnimation_IkRigEdits_AFailedEditChangesNothing) {
    RigBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle body = bench.AddSolver<FullBodyIkSolverDefinition>();
    const Name goal = bench.AddGoal("hand", "hand_l");
    const Name goals[] = {goal, bench.Intern("missing")};
    const usize steps = bench.History().UndoCount();
    const auto connected = bench.Edits().ConnectGoals(goals, One(body));
    CHECK(!connected);
    CHECK(connected.Error() == ErrorCode::NotFound);
    CHECK(bench.failures == 1);
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.goals.IsEmpty());
    CHECK(bench.History().UndoCount() == steps);
    CHECK(bench.History().Depth() == 0);
}

TEST(EditorAnimation_IkRigEdits_DeletingAGoalFreesItsUsers) {
    RigBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle limb = bench.AddSolver<LimbIkSolverDefinition>();
    const ObjectHandle body = bench.AddSolver<FullBodyIkSolverDefinition>();
    const ObjectHandle solvers[] = {limb, body};
    const Name goal = bench.AddGoal("hand", "hand_l", solvers);
    const Name bone = bench.Intern("spine_01");
    REQUIRE(bench.Edits().AddBoneSettings(One(bone), solvers));
    REQUIRE(bench.Get<FullBodyIkSolverDefinition>(body).settings.bones.Size() == 1);

    const IkRigSettingKey setting{body, bone};
    const auto removed = bench.Edits().Remove(
        {.goals = One(goal), .boneSettings = Span<const IkRigSettingKey>(&setting, 1)});
    REQUIRE(removed);
    CHECK(bench.Rig().goals.IsEmpty());
    CHECK(bench.Get<LimbIkSolverDefinition>(limb).settings.goal.IsNone());
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.goals.IsEmpty());
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.bones.IsEmpty());

    REQUIRE(bench.Undo());
    CHECK(bench.Rig().goals.Size() == 1);
    CHECK(bench.Get<LimbIkSolverDefinition>(limb).settings.goal == goal);
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.bones.Size() == 1);
}

TEST(EditorAnimation_IkRigEdits_SolversComeBackInTheirOrder) {
    RigBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle first = bench.AddSolver<LimbIkSolverDefinition>();
    const ObjectHandle second = bench.AddSolver<FullBodyIkSolverDefinition>();
    const ObjectHandle third = bench.AddSolver<LimbIkSolverDefinition>();
    const Name goal = bench.AddGoal("hand", "hand_l", One(third));
    REQUIRE(bench.Edits().MoveSolver(first, 2));
    CHECK(bench.Rig().solvers.View()[0] == second);
    CHECK(bench.Rig().solvers.View()[2] == first);
    REQUIRE(bench.Edits().MoveSolver(first, 0));
    CHECK(bench.Rig().solvers.View()[0] == first);

    const ObjectHandle removed[] = {first, third};
    REQUIRE(bench.Edits().RemoveSolvers(removed));
    REQUIRE(bench.Rig().solvers.Size() == 1);
    CHECK(bench.Rig().solvers.View()[0] == second);
    REQUIRE(bench.Undo());
    REQUIRE(bench.Rig().solvers.Size() == 3);
    CHECK(bench.Get<LimbIkSolverDefinition>(bench.Rig().solvers.View()[2]).settings.goal == goal);

    REQUIRE(bench.Edits().SetSolverEnabled(second, false));
    CHECK(!bench.Get<FullBodyIkSolverDefinition>(second).isEnabled);
    CHECK(!bench.Edits().MoveSolver(second, 9));
}

TEST(EditorAnimation_IkRigEdits_AChainCanBringItsGoal) {
    RigBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle body = bench.AddSolver<FullBodyIkSolverDefinition>();
    Array<Name> made(bench.env.allocator);
    const IkRigChainRequest chain{.name = "LeftArm",
                                  .startBone = bench.Intern("upperarm_l"),
                                  .endBone = bench.Intern("hand_l"),
                                  .addsGoal = true};
    REQUIRE(bench.Edits().AddChains(Span<const IkRigChainRequest>(&chain, 1),
                                    {.solvers = One(body)}, made));
    REQUIRE(bench.Rig().goals.Size() == 1);
    CHECK(bench.Rig().goals[0].name == bench.Intern("LeftArm_Goal"));
    CHECK(bench.Rig().goals[0].bone == chain.endBone);
    CHECK(bench.Rig().chains[0].goal == bench.Rig().goals[0].name);
    CHECK(bench.Get<FullBodyIkSolverDefinition>(body).settings.goals.Size() == 1);
    REQUIRE(bench.Undo());
    CHECK(bench.Rig().goals.IsEmpty());
    CHECK(bench.Rig().chains.IsEmpty());
}

TEST(EditorAnimation_IkRigEdits_AutoIkReusesThePelvisSolver) {
    RigBench bench;
    REQUIRE(bench.ready);
    RigTemplateMatch match(bench.env.allocator);
    match.templateName = "Test";
    match.pelvisBone = bench.Intern("pelvis");
    IkRigChain arm;
    arm.name = bench.Intern("LeftArm");
    arm.startBone = bench.Intern("upperarm_l");
    arm.endBone = bench.Intern("hand_l");
    arm.goal = bench.Intern("LeftHandIK");
    REQUIRE(match.chains.TryPushBack(arm));

    IkRigAutoIkResult result(bench.env.allocator);
    REQUIRE(bench.Edits().ApplyAutoIk(match, result));
    CHECK(result.hasStartBone);
    // 사슬을 만들지 않았으므로 목표를 적을 곳이 없다.
    CHECK(result.looseChains.Size() == 1);
    CHECK(bench.Rig().solvers.Size() == 1);
    CHECK(bench.Rig().goals.Size() == 1);

    REQUIRE(bench.Edits().ApplyAutoChains(match));
    IkRigAutoIkResult again(bench.env.allocator);
    REQUIRE(bench.Edits().ApplyAutoIk(match, again));
    CHECK(again.looseChains.IsEmpty());
    CHECK(bench.Rig().solvers.Size() == 1);
    CHECK(bench.Rig().goals.Size() == 1);
    CHECK(bench.Rig().chains[0].goal == arm.goal);
}

} // namespace rocks::editor
