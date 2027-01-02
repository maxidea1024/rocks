#include "../../../Runtime/IkRig/Tests/IkRigTestSupport.h"

#include <IkRig/BodyMoverIkSolverDefinition.generated.h>
#include <IkRig/BodyMoverIkSolverDefinition.h>
#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <IkRig/PoleIkSolverDefinition.generated.h>
#include <IkRig/PoleIkSolverDefinition.h>
#include <IkRig/SetTransformIkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.h>
#include <IkRig/StretchLimbIkSolverDefinition.generated.h>
#include <IkRig/StretchLimbIkSolverDefinition.h>
#include <IkRigTestFixtures/TestLiftIkSolverDefinition.generated.h>
#include <IkRigTestFixtures/TestLiftIkSolverDefinition.h>
#include <IkRigTestFixtures/TestTwoGoalIkSolverDefinition.generated.h>
#include <IkRigTestFixtures/TestTwoGoalIkSolverDefinition.h>
#include <IkRigTools/IkSolverLinkEditor.h>
#include <TestSupport/Test.h>

// 솔버가 알린 칸으로 목표와 본을 고치는 일의 시험이다(Docs/Design/IkRig 6.15절).

namespace rocks {
namespace {

using ik_rig_fixture::TestLiftIkSolverDefinition;
using ik_rig_fixture::TestTwoGoalIkSolverDefinition;
using ik_test::BodyBone;
using ik_test::RigScene;

// 솔버 하나와 그 편집기다.
template <class T>
struct LinkScene : RigScene {
    LinkScene() noexcept {
        solver = ready ? AddSolver<T>() : nullptr;
        ready = ready && solver != nullptr;
        if (ready) {
            handle = Rig().solvers.View()[0];
        }
    }

    IkSolverLinkEditor Edit() noexcept {
        IkSolverLinkEditor editor(registry, access, handle);
        ready = ready && editor.Open().IsOk();
        return editor;
    }

    T* solver = nullptr;
    ObjectHandle handle;
};

bool Changed(const Result<bool>& result) noexcept {
    return result && result.Value();
}

bool Same(const Result<bool>& result) noexcept {
    return result && !result.Value();
}

template <class T>
void CheckLinks() noexcept {
    LinkScene<T> scene;
    REQUIRE(scene.ready);
    StringView field;
    CHECK(CheckIkSolverLinks(scene.registry, scene.access, scene.handle, &field));
    CHECK(field.IsEmpty());
}

} // namespace

TEST(IkSolverLinks_EveryKindNamesRealFields) {
    CheckLinks<LimbIkSolverDefinition>();
    CheckLinks<StretchLimbIkSolverDefinition>();
    CheckLinks<PoleIkSolverDefinition>();
    CheckLinks<BodyMoverIkSolverDefinition>();
    CheckLinks<SetTransformIkSolverDefinition>();
    CheckLinks<FullBodyIkSolverDefinition>();
    CheckLinks<TestLiftIkSolverDefinition>();
    CheckLinks<TestTwoGoalIkSolverDefinition>();
}

TEST(IkSolverLinks_ALimbFollowsItsGoal) {
    LinkScene<LimbIkSolverDefinition> scene;
    REQUIRE(scene.ready);
    auto editor = scene.Edit();
    REQUIRE(scene.ready);
    const LimbIkSettings& settings = scene.solver->settings;
    const Name goal = scene.Intern("hand");
    const Name right = scene.Intern("RightHand");
    const Name left = scene.Intern("LeftHand");
    CHECK(editor.Has(IkSolverLinkKind::StartBone));
    CHECK(!editor.Has(IkSolverLinkKind::EndBone));
    CHECK(!editor.Has(IkSolverLinkKind::Bones));

    CHECK(Changed(editor.ConnectGoal(goal, right)));
    CHECK(settings.goal == goal);
    CHECK(settings.endBone == right);
    CHECK(Same(editor.ConnectGoal(goal, right)));
    CHECK(Changed(editor.UsesGoal(goal)));
    CHECK(Same(editor.UsesGoal(Name{})));

    CHECK(Changed(editor.MoveGoal(goal, right, left)));
    CHECK(settings.endBone == left);
    CHECK(Changed(editor.RenameGoal(goal, scene.Intern("grip"))));
    CHECK(settings.goal == scene.Intern("grip"));
    CHECK(Same(editor.RenameGoal(goal, scene.Intern("other"))));

    CHECK(Changed(editor.SetStartBone(scene.Intern("LeftUpperArm"))));
    CHECK(Same(editor.SetStartBone(scene.Intern("LeftUpperArm"))));
    CHECK(Same(editor.SetEndBone(right)));
    CHECK(Same(editor.AddBone(right)));

    CHECK(Changed(editor.DisconnectGoal(scene.Intern("grip"), left)));
    CHECK(settings.goal == Name{});
    CHECK(settings.endBone == Name{});
    CHECK(settings.startBone == scene.Intern("LeftUpperArm"));
}

TEST(IkSolverLinks_KeepABoneTheUserChose) {
    LinkScene<SetTransformIkSolverDefinition> scene;
    REQUIRE(scene.ready);
    auto editor = scene.Edit();
    REQUIRE(scene.ready);
    const Name goal = scene.Intern("hand");
    const Name target = scene.Intern("ik_hand");
    REQUIRE(Changed(editor.ConnectGoal(goal, target)));
    scene.solver->settings.bone = scene.Intern("RightHand");

    CHECK(Same(editor.MoveGoal(goal, target, scene.Intern("ik_gun"))));
    CHECK(scene.solver->settings.bone == scene.Intern("RightHand"));
    CHECK(Changed(editor.DisconnectGoal(goal, target)));
    CHECK(scene.solver->settings.bone == scene.Intern("RightHand"));
    CHECK(scene.solver->settings.goal == Name{});
}

// UE의 늘이기 솔버는 목표의 본을 바꾸면 시작 본을 고친다.
TEST(IkSolverLinks_AStretchLimbKeepsItsStartBone) {
    LinkScene<StretchLimbIkSolverDefinition> scene;
    REQUIRE(scene.ready);
    auto editor = scene.Edit();
    REQUIRE(scene.ready);
    const Name start = scene.Intern("RightUpperArm");
    const Name goal = scene.Intern("hand");
    REQUIRE(Changed(editor.SetStartBone(start)));
    REQUIRE(Changed(editor.ConnectGoal(goal, scene.Intern("RightHand"))));
    CHECK(Changed(editor.MoveGoal(goal, scene.Intern("RightHand"), scene.Intern("RightLowerArm"))));
    CHECK(scene.solver->settings.startBone == start);
    CHECK(scene.solver->settings.endBone == scene.Intern("RightLowerArm"));
}

TEST(IkSolverLinks_APoleKeepsItsEndBoneUntilTheGoalMoves) {
    LinkScene<PoleIkSolverDefinition> scene;
    REQUIRE(scene.ready);
    auto editor = scene.Edit();
    REQUIRE(scene.ready);
    const Name goal = scene.Intern("knee");
    const Name foot = scene.Intern("LeftFoot");
    REQUIRE(Changed(editor.SetEndBone(foot)));
    REQUIRE(Changed(editor.ConnectGoal(goal, foot)));
    CHECK(scene.solver->settings.endBone == foot);
    CHECK(Changed(editor.MoveGoal(goal, foot, scene.Intern("RightFoot"))));
    CHECK(scene.solver->settings.endBone == scene.Intern("RightFoot"));
    CHECK(Same(editor.MoveGoal(goal, foot, scene.Intern("LeftCalf"))));
    CHECK(Changed(editor.DisconnectGoal(goal, scene.Intern("RightFoot"))));
    CHECK(scene.solver->settings.endBone == scene.Intern("RightFoot"));
}

TEST(IkSolverLinks_AFullBodyKeepsOneItemForEachGoalAndBone) {
    LinkScene<FullBodyIkSolverDefinition> scene;
    REQUIRE(scene.ready);
    auto editor = scene.Edit();
    REQUIRE(scene.ready);
    FullBodyIkSettings& settings = scene.solver->settings;
    const Name hand = scene.Intern("hand");
    const Name foot = scene.Intern("foot");
    const Name chest = scene.Intern("Chest");
    CHECK(Changed(editor.ConnectGoal(hand, scene.Intern("RightHand"))));
    CHECK(Changed(editor.ConnectGoal(foot, scene.Intern("LeftFoot"))));
    CHECK(Same(editor.ConnectGoal(hand, scene.Intern("RightHand"))));
    REQUIRE(settings.goals.Size() == 2);
    settings.goals[1].chainDepth = 3;

    CHECK(Changed(editor.AddBone(chest)));
    CHECK(Same(editor.AddBone(chest)));
    CHECK(Changed(editor.HasBone(chest)));
    REQUIRE(settings.bones.Size() == 1);

    CHECK(Changed(editor.RenameGoal(foot, scene.Intern("step"))));
    CHECK(settings.goals[1].goal == scene.Intern("step"));
    CHECK(settings.goals[1].chainDepth == 3);
    auto item = editor.FindItem(IkSolverLinkKind::Goals, scene.Intern("step"));
    CHECK((item && item.Value() == 1));

    // 겹쳐 적힌 줄도 모두 지운다.
    FullBodyIkGoal repeated;
    repeated.goal = hand;
    REQUIRE(settings.goals.TryPushBack(repeated));
    CHECK(Changed(editor.DisconnectGoal(hand, Name{})));
    REQUIRE(settings.goals.Size() == 1);
    CHECK(settings.goals[0].chainDepth == 3);
    CHECK(Changed(editor.RemoveBone(chest)));
    CHECK(Same(editor.RemoveBone(chest)));
    CHECK(settings.bones.IsEmpty());
}

TEST(IkSolverLinks_FillsTheEmptyGoalFieldFirst) {
    LinkScene<TestTwoGoalIkSolverDefinition> scene;
    REQUIRE(scene.ready);
    auto editor = scene.Edit();
    REQUIRE(scene.ready);
    const Name first = scene.Intern("first");
    const Name second = scene.Intern("second");
    const Name third = scene.Intern("third");
    CHECK(Changed(editor.ConnectGoal(first, Name{})));
    CHECK(Changed(editor.ConnectGoal(second, Name{})));
    CHECK(scene.solver->aimGoal == first);
    CHECK(scene.solver->poleGoal == second);
    CHECK(Changed(editor.ConnectGoal(third, Name{})));
    CHECK(scene.solver->aimGoal == third);
    CHECK(Changed(editor.DisconnectGoal(third, Name{})));
    CHECK(Changed(editor.ConnectGoal(first, Name{})));
    CHECK(scene.solver->aimGoal == first);
    CHECK(scene.solver->poleGoal == second);
}

TEST(IkSolverLinks_MarksTheBonesASolverMoves) {
    LinkScene<FullBodyIkSolverDefinition> body;
    REQUIRE(body.ready);
    body.AddGoal("hand", "RightHand");
    body.AddGoal("head", "Head");
    auto editor = body.Edit();
    REQUIRE(body.ready);
    Array<bool> marked(body.env.allocator);
    const IkHierarchy& hierarchy = body.body.hierarchy;
    REQUIRE(Changed(editor.ConnectGoal(body.Intern("hand"), body.Intern("RightHand"))));

    // 시작 본이 없으면 아무것도 움직이지 않는다.
    REQUIRE(editor.MarkAffectedBones(hierarchy, body.Rig().goals.View(), marked));
    REQUIRE(marked.Size() == hierarchy.BoneCount());
    CHECK(!marked[BodyBone::RightHand]);

    REQUIRE(Changed(editor.SetStartBone(body.Intern("Pelvis"))));
    REQUIRE(editor.MarkAffectedBones(hierarchy, body.Rig().goals.View(), marked));
    CHECK(!marked[BodyBone::Root]);
    CHECK(marked[BodyBone::Pelvis]);
    CHECK(marked[BodyBone::Chest]);
    CHECK(marked[BodyBone::RightHand]);
    // 잇지 않은 목표의 본과, 목표로 가지 않는 가지다.
    CHECK(!marked[BodyBone::Head]);
    CHECK(!marked[BodyBone::LeftHand]);

    LinkScene<LimbIkSolverDefinition> limb;
    REQUIRE(limb.ready);
    auto limbEditor = limb.Edit();
    REQUIRE(Changed(limbEditor.SetStartBone(limb.Intern("LeftUpperArm"))));
    REQUIRE(limbEditor.MarkAffectedBones(limb.body.hierarchy, limb.Rig().goals.View(), marked));
    CHECK(marked[BodyBone::LeftUpperArm]);
    CHECK(marked[BodyBone::LeftFinger]);
    CHECK(!marked[BodyBone::LeftShoulder]);

    LinkScene<SetTransformIkSolverDefinition> set;
    REQUIRE(set.ready);
    set.AddGoal("hand", "LeftHand");
    auto setEditor = set.Edit();
    REQUIRE(Changed(setEditor.ConnectGoal(set.Intern("hand"), set.Intern("LeftHand"))));
    REQUIRE(setEditor.MarkAffectedBones(set.body.hierarchy, set.Rig().goals.View(), marked));
    CHECK(marked[BodyBone::LeftFinger]);
    CHECK(!marked[BodyBone::LeftLowerArm]);
}

TEST(IkSolverLinks_TheQuietBuildGivesTheSameRigWithoutWarnings) {
    LinkScene<LimbIkSolverDefinition> scene;
    REQUIRE(scene.ready);
    ik_test::RigWarnings warnings;
    REQUIRE(warnings.ready);
    auto quiet = BuildIkRigTemplate(scene.registry, scene.access, scene.rig, scene.env.allocator,
                                    IkRigIssueReport::None);
    REQUIRE(quiet);
    CHECK(quiet.Value()->Solvers().Size() == 1);
    CHECK(warnings.Count() == 0);
    REQUIRE(scene.Build());
    CHECK(warnings.Count() > 0);
}

} // namespace rocks
