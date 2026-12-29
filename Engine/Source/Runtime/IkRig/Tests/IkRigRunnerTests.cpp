#include "IkRigTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/BodyMoverIkSolverDefinition.generated.h>
#include <IkRig/BodyMoverIkSolverDefinition.h>
#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRigRunner.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <string.h>

// rig를 메시에 연결하고 캐릭터마다 푸는 시험이다(Docs/Design/IkRig 5.1·5.5절).
namespace rocks {

namespace ik_rig_runner_tests_file {

using namespace ik_test;

// 푼 결과의 component 변환을 다시 구한다.
class Posed {
public:
    Posed(const IkHierarchy& hierarchy, Span<const Transform3f> local,
          Allocator& allocator) noexcept
        : pose_(allocator) {
        if (pose_.Prepare(hierarchy)) {
            pose_.Load(local);
        }
    }

    Vec3d At(uint32 bone) const noexcept {
        return pose_.Component(bone).translation;
    }

private:
    IkPose pose_;
};

bool CopyPose(const TestRig& rig, Array<Transform3f>& out) noexcept {
    out.Clear();
    return out.TryAppend(rig.local.View()).IsOk();
}

bool SamePose(Span<const Transform3f> left, Span<const Transform3f> right) noexcept {
    return left.Size() == right.Size() &&
           memcmp(left.Data(), right.Data(), left.Size() * sizeof(Transform3f)) == 0;
}

// 메시 기준 자리에 두고, 본의 회전은 그대로 두는 목표다.
IkGoal At(Name name, const Vec3d& position) noexcept {
    IkGoal goal;
    goal.name = name;
    goal.position = position;
    goal.rotationAlpha = 0.0f;
    return goal;
}

// 팔과 다리를 푸는 rig를 사람 뼈대에 연결한 것이다.
struct TwoLimbs {
    TwoLimbs() noexcept
        : local(scene.env.allocator), runner(scene.env.allocator), hand(scene.Intern("hand")),
          foot(scene.Intern("foot")) {
        scene.FillTwoLimbs();
        if (!scene.ready) {
            return;
        }

        made = scene.Build();
        if (made.Get() == nullptr) {
            return;
        }

        binding = scene.BindTo(made, scene.body);
        ready =
            binding.Get() != nullptr && runner.Bind(binding).IsOk() && CopyPose(scene.body, local);
    }

    Vec3d Start(uint32 bone) const noexcept {
        return scene.body.Position(bone);
    }

    Vec3d Now(uint32 bone) noexcept {
        return Posed(runner.Binding()->Hierarchy(), local.View(), scene.env.allocator).At(bone);
    }

    RigScene scene;
    SharedPtr<const IkRigTemplate> made;
    SharedPtr<const IkRigBinding> binding;
    Array<Transform3f> local;
    IkRigRunner runner;
    Name hand;
    Name foot;
    bool ready = false;
};

// source의 본을 거꾸로 늘어놓을 수 없으므로(부모가 앞에 있어야 한다), 맨 앞에 본 셋을 더해 번호를
// 모두 민다.
constexpr uint32 AddedBones = 3;

bool ShiftBones(RigScene& scene, TestRig& out) noexcept {
    bool isGood = true;
    for (const StringView name : {"Root", "Offset", "Sway"}) {
        const int32 parent = static_cast<int32>(out.boneNames.Size()) - 1;
        isGood = isGood && out.boneNames.TryPushBack(scene.Intern(name)).IsOk() &&
                 out.parents.TryPushBack(parent).IsOk() &&
                 out.local.TryPushBack(Transform3f::Identity()).IsOk();
    }

    for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
        const int32 parent = scene.body.parents[bone];
        isGood = isGood && out.boneNames.TryPushBack(scene.body.boneNames[bone]).IsOk() &&
                 out.parents.TryPushBack(parent + static_cast<int32>(AddedBones)).IsOk() &&
                 out.local.TryPushBack(scene.body.local[bone]).IsOk();
    }

    out.rawBoneCount = BodyBone::Count + AddedBones;
    return isGood;
}

constexpr double Reached = 1.0e-3;
constexpr uint32 Hand = BodyBone::RightHand;
constexpr uint32 Foot = BodyBone::LeftFoot;
constexpr Vec3d HandStep{-6.0, 4.0, 5.0};
constexpr Vec3d FootStep{5.0, -3.0, 8.0};

} // namespace ik_rig_runner_tests_file

using namespace ik_rig_runner_tests_file;

TEST(IkRigRunner_MovesTheGoalBones) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    CHECK(limbs.runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    CHECK(limbs.runner.SetGoal(At(limbs.foot, limbs.Start(Foot) + FootStep)));
    const IkRigSolveResult result = limbs.runner.Solve({}, limbs.local.View());
    CHECK(result.isChanged && result.rejectedSolver == IkRigSolveResult::NoSolver);
    CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand) + HandStep, Reached));
    CHECK(NearPoint(limbs.Now(Foot), limbs.Start(Foot) + FootStep, Reached));
    CHECK(NearPoint(limbs.Now(BodyBone::Head), limbs.Start(BodyBone::Head), Reached));
}

// 부르는 쪽의 pose 위에서 풀어도 같다. pose의 뼈대는 기준 pose가 달라도 된다.
TEST(IkRigSolveState_SolvesOnTheGivenPose) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    const IkGoal hand = At(limbs.hand, limbs.Start(Hand) + HandStep);
    CHECK(limbs.runner.SetGoal(hand));

    Allocator& allocator = limbs.scene.env.allocator;
    Array<Transform3f> otherReference(allocator);
    REQUIRE(CopyPose(limbs.scene.body, otherReference));
    for (Transform3f& bone : otherReference) {
        bone.translation *= 1.5f;
    }

    IkHierarchyInput input = RigScene::InputOf(limbs.scene.body);
    input.referenceLocal = otherReference.View();
    IkHierarchy hierarchy(allocator);
    REQUIRE(hierarchy.Build(input));
    IkPose pose(allocator);
    REQUIRE(pose.Prepare(hierarchy));
    pose.Load(limbs.local.View());

    IkRigSolveState state(allocator);
    REQUIRE(state.Bind(limbs.binding));
    CHECK(state.Binding() == limbs.binding.Get());
    CHECK(state.SetGoal(hand));
    CHECK(state.Solve({}, pose).isChanged);
    CHECK(Distance(pose.Component(Hand).translation, limbs.Start(Hand) + HandStep) < Reached);

    Array<Transform3f> solved(allocator);
    REQUIRE(CopyPose(limbs.scene.body, solved));
    pose.Store(solved.View());
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(SamePose(solved.View(), limbs.local.View()));
}

TEST(IkRigRunner_LeavesThePoseWithoutGoals) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    CHECK(!limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(SamePose(limbs.local.View(), limbs.scene.body.local.View()));

    // 지우면 본의 자리로 돌아간다.
    CHECK(limbs.runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    REQUIRE(CopyPose(limbs.scene.body, limbs.local));
    limbs.runner.ClearGoals();
    CHECK(!limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(SamePose(limbs.local.View(), limbs.scene.body.local.View()));
}

// 목표를 주지 않으면 이 솔버들은 pose를 그대로 둔다. 늘이기, 무릎 방향, 다른 본을 옮기는 본 정하기
// 솔버는 그렇지 않다(2.3절).
TEST(IkRigRunner_LeavesTheBodyWithoutGoals) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("hand", "RightHand");
    scene.AddGoal("foot", "LeftFoot");
    auto* const body = scene.AddSolver<BodyMoverIkSolverDefinition>();
    auto* const full = scene.AddSolver<FullBodyIkSolverDefinition>();
    REQUIRE(body != nullptr && full != nullptr);
    body->settings.bodyBone = scene.Intern("Pelvis");
    full->settings.rootBone = scene.Intern("Pelvis");
    for (const StringView name : {"hand", "foot"}) {
        BodyMoverIkGoal follow;
        follow.goal = scene.Intern(name);
        FullBodyIkGoal reach;
        reach.goal = scene.Intern(name);
        REQUIRE(body->settings.goals.TryPushBack(follow));
        REQUIRE(full->settings.goals.TryPushBack(reach));
    }

    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    const auto binding = scene.BindTo(made, scene.body);
    REQUIRE(binding.Get() != nullptr && binding->Issues().IsEmpty());
    IkRigRunner runner(scene.env.allocator);
    REQUIRE(runner.Bind(binding));
    Array<Transform3f> local(scene.env.allocator);
    REQUIRE(CopyPose(scene.body, local));
    (void)runner.Solve({}, local.View());
    const Posed posed(binding->Hierarchy(), local.View(), scene.env.allocator);
    for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
        CHECK(NearPoint(posed.At(bone), scene.body.Position(bone), Reached));
    }
}

TEST(IkRigRunner_ClearsOneGoal) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    CHECK(limbs.runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    CHECK(limbs.runner.SetGoal(At(limbs.foot, limbs.Start(Foot) + FootStep)));
    CHECK(limbs.runner.ClearGoal(limbs.hand));
    CHECK(limbs.runner.ClearGoal(limbs.scene.Intern("nothing")).Error() == ErrorCode::NotFound);
    CHECK(limbs.runner.ClearGoal(Name{}).Error() == ErrorCode::NotFound);
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand), Reached));
    CHECK(NearPoint(limbs.Now(Foot), limbs.Start(Foot) + FootStep, Reached));
}

TEST(IkRigRunner_KeepsTheOldGoalOnWrongInput) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    CHECK(limbs.runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    IkGoal wrong = At(limbs.hand, Vec3d(0.0, platform::PlatformMath::QuietNaN<double>(), 0.0));
    CHECK(limbs.runner.SetGoal(wrong).Error() == ErrorCode::InvalidArgument);
    CHECK(limbs.runner.SetGoal(At(limbs.scene.Intern("nothing"), Vec3d::Zero())).Error() ==
          ErrorCode::NotFound);
    CHECK(limbs.runner.SetGoal(At(Name{}, Vec3d::Zero())).Error() == ErrorCode::NotFound);
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand) + HandStep, Reached));
}

TEST(IkRigRunner_UsesTheComponentTransformForWorldGoals) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    IkRigSolveInput input;
    input.componentToWorld = Transform3d(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.7),
                                         Vec3d(300.0, -50.0, 20.0), Vec3d(2.0, 2.0, 2.0));
    IkGoal goal =
        At(limbs.hand, input.componentToWorld.TransformPoint(limbs.Start(Hand) + HandStep));
    goal.positionSpace = IkGoalSpace::World;
    CHECK(limbs.runner.SetGoal(goal));
    CHECK(limbs.runner.Solve(input, limbs.local.View()).isChanged);
    CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand) + HandStep, Reached));
}

TEST(IkRigRunner_FollowsTheSourceBone) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    IkGoal goal = At(limbs.hand, Vec3d::Zero());
    goal.sourceBone = limbs.scene.Intern("LeftHand");
    goal.positionAlpha = 0.25f;
    CHECK(limbs.runner.SetGoal(goal));
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    const Vec3d expected = Lerp(limbs.Start(Hand), limbs.Start(BodyBone::LeftHand), 0.25);
    CHECK(NearPoint(limbs.Now(Hand), expected, Reached));

    // 본을 다시 정하면 새 본을, 비우면 준 자리를 본다.
    REQUIRE(CopyPose(limbs.scene.body, limbs.local));
    CHECK(limbs.runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand) + HandStep, Reached));
}

// 지운 목표는 앞에서 따라가던 본을 다시 쓰지 않는다. 같은 본을 다시 주면 그 본을 따라간다.
TEST(IkRigRunner_ForgetsTheSourceBoneOfClearedGoals) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    IkGoal follow = At(limbs.hand, Vec3d::Zero());
    follow.sourceBone = limbs.scene.Intern("LeftHand");
    follow.positionAlpha = 0.25f;
    const Vec3d followed = Lerp(limbs.Start(Hand), limbs.Start(BodyBone::LeftHand), 0.25);
    const IkGoal fixed = At(limbs.hand, limbs.Start(Hand) + HandStep);
    for (const bool clearsAll : {false, true}) {
        CHECK(limbs.runner.SetGoal(follow));
        if (clearsAll) {
            limbs.runner.ClearGoals();
        } else {
            CHECK(limbs.runner.ClearGoal(limbs.hand));
        }

        REQUIRE(CopyPose(limbs.scene.body, limbs.local));
        CHECK(!limbs.runner.Solve({}, limbs.local.View()).isChanged);
        CHECK(limbs.runner.SetGoal(fixed));
        CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
        CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand) + HandStep, Reached));
        limbs.runner.ClearGoals();
        CHECK(limbs.runner.SetGoal(follow));
        REQUIRE(CopyPose(limbs.scene.body, limbs.local));
        CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
        CHECK(NearPoint(limbs.Now(Hand), followed, Reached));
    }
}

// 본의 번호가 다른 메시에서는 따라갈 본을 다시 찾는다. 없는 메시에서는 본의 자리에 머문다.
TEST(IkRigRunner_FindsTheSourceBoneInEachMesh) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    TestRig shifted;
    TestRig hooked;
    REQUIRE(ShiftBones(limbs.scene, shifted) && ShiftBones(limbs.scene, hooked));
    hooked.boneNames[BodyBone::LeftHand + AddedBones] = limbs.scene.Intern("Hook");
    const auto other = limbs.scene.BindTo(limbs.made, shifted);
    const auto without = limbs.scene.BindTo(limbs.made, hooked);
    REQUIRE(other.Get() != nullptr && without.Get() != nullptr);
    CHECK(other->Issues().IsEmpty() && without->Issues().IsEmpty());
    IkGoal follow = At(limbs.hand, Vec3d::Zero());
    follow.sourceBone = limbs.scene.Intern("LeftHand");
    follow.positionAlpha = 0.25f;
    CHECK(!limbs.runner.IsSourceBoneMissing(limbs.hand));
    CHECK(limbs.runner.SetGoal(follow));
    CHECK(limbs.runner.SetGoal(At(limbs.foot, limbs.Start(Foot) + FootStep)));
    const Vec3d followed = Lerp(limbs.Start(Hand), limbs.Start(BodyBone::LeftHand), 0.25);
    const struct {
        const SharedPtr<const IkRigBinding>& binding;
        const TestRig& mesh;
        uint32 added;
        bool isMissing;
    } steps[] = {{other, shifted, AddedBones, false},
                 {without, hooked, AddedBones, true},
                 {limbs.binding, limbs.scene.body, 0, false}};
    for (const auto& step : steps) {
        REQUIRE(limbs.runner.Bind(step.binding));
        REQUIRE(CopyPose(step.mesh, limbs.local));
        CHECK(limbs.runner.IsSourceBoneMissing(limbs.hand) == step.isMissing);
        CHECK(!limbs.runner.IsSourceBoneMissing(limbs.foot));
        CHECK(!limbs.runner.IsSourceBoneMissing(limbs.scene.Intern("nothing")));
        CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
        const Vec3d hand = step.isMissing ? limbs.Start(Hand) : followed;
        CHECK(NearPoint(limbs.Now(Hand + step.added), hand, Reached));
        CHECK(NearPoint(limbs.Now(Foot + step.added), limbs.Start(Foot) + FootStep, Reached));
    }

    // 없는 본을 주면 바로 알 수 있고, 지우면 없어진다.
    follow.sourceBone = limbs.scene.Intern("Hook");
    CHECK(limbs.runner.SetGoal(follow));
    CHECK(limbs.runner.IsSourceBoneMissing(limbs.hand));
    CHECK(limbs.runner.ClearGoal(limbs.hand));
    CHECK(!limbs.runner.IsSourceBoneMissing(limbs.hand));
}

// 목표 둘 가운데 하나를 쓰지 못하는 솔버는 나머지로 돈다.
TEST(IkRigRunner_RunsWithTheRemainingGoals) {
    for (const bool isMissing : {false, true}) {
        RigScene scene;
        REQUIRE(scene.ready);
        scene.AddGoal("left", "LeftFoot");
        scene.AddGoal("right", isMissing ? "NotInThisMesh" : "RightFoot");
        auto* const body = scene.AddSolver<BodyMoverIkSolverDefinition>();
        REQUIRE(body != nullptr);
        body->settings.bodyBone = scene.Intern("Pelvis");
        BodyMoverIkGoal follow;
        follow.goal = scene.Intern("left");
        REQUIRE(body->settings.goals.TryPushBack(follow));
        follow.goal = scene.Intern("right");
        follow.influence = isMissing ? 1.0f : platform::PlatformMath::QuietNaN<float>();
        REQUIRE(body->settings.goals.TryPushBack(follow));
        const auto made = scene.Build();
        REQUIRE(made.Get() != nullptr);
        const auto binding = scene.BindTo(made, scene.body);
        REQUIRE(binding.Get() != nullptr && binding->Solvers().Size() == 1);
        const IkRigBindIssue& issue = binding->Issues().Last();
        CHECK(issue.solver == 0 && !issue.isResting && issue.name == scene.Intern("right"));
        CHECK(issue.issue ==
              (isMissing ? IkBindIssue::GoalWithoutBone : IkBindIssue::InvalidSetting));
        IkRigRunner runner(scene.env.allocator);
        REQUIRE(runner.Bind(binding));
        const Vec3d step(0.0, 0.0, -7.0);
        CHECK(runner.SetGoal(At(scene.Intern("left"), scene.body.Position(Foot) + step)));
        Array<Transform3f> local(scene.env.allocator);
        REQUIRE(CopyPose(scene.body, local));
        CHECK(runner.Solve({}, local.View()).isChanged);
        const Posed posed(binding->Hierarchy(), local.View(), scene.env.allocator);
        CHECK(NearPoint(posed.At(BodyBone::Pelvis), scene.body.Position(BodyBone::Pelvis) + step,
                        Reached));
    }
}

TEST(IkRigRunner_ReportsTheSolverThatWasRejected) {
    // 솔버의 번호는 끈 솔버까지 센 에셋의 번호다.
    RigScene scene;
    REQUIRE(scene.ready);
    auto* const disabled = scene.AddSolver<LimbIkSolverDefinition>();
    REQUIRE(disabled != nullptr);
    disabled->isEnabled = false;
    scene.FillTwoLimbs();
    const auto made = scene.Build();
    REQUIRE(scene.ready && made.Get() != nullptr);
    const auto binding = scene.BindTo(made, scene.body);
    REQUIRE(binding.Get() != nullptr);
    IkRigRunner runner(scene.env.allocator);
    REQUIRE(runner.Bind(binding));
    const Vec3d outside(0.0, 1.0e300, 0.0);
    const Vec3d foot = scene.body.Position(Foot) + FootStep;
    CHECK(runner.SetGoal(At(scene.Intern("foot"), foot)));
    CHECK(runner.SetGoal(At(scene.Intern("hand"), outside)));
    Array<Transform3f> local(scene.env.allocator);
    REQUIRE(CopyPose(scene.body, local));
    IkRigSolveResult result = runner.Solve({}, local.View());
    CHECK(result.isChanged && result.rejectedSolver == 1);
    CHECK(NearPoint(Posed(binding->Hierarchy(), local.View(), scene.env.allocator).At(Foot), foot,
                    Reached));
    // 여럿이면 첫 번호다.
    CHECK(runner.SetGoal(At(scene.Intern("foot"), outside)));
    REQUIRE(CopyPose(scene.body, local));
    result = runner.Solve({}, local.View());
    CHECK(!result.isChanged && result.rejectedSolver == 1);
    CHECK(SamePose(local.View(), scene.body.local.View()));
}

// 팔이 없는 메시에서는 팔만 쉬고, 있는 메시로 돌아오면 준 목표로 다시 돈다.
TEST(IkRigRunner_KeepsGoalsAcrossMeshes) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    TestRig legs;
    for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
        // 오른손의 이름만 다르다.
        REQUIRE(legs.boneNames.TryPushBack(bone == Hand ? limbs.scene.Intern("Hook")
                                                        : limbs.scene.body.boneNames[bone]));
        REQUIRE(legs.parents.TryPushBack(limbs.scene.body.parents[bone]));
        REQUIRE(legs.local.TryPushBack(limbs.scene.body.local[bone]));
    }

    legs.rawBoneCount = BodyBone::Count;
    const auto other = limbs.scene.BindTo(limbs.made, legs);
    REQUIRE(other.Get() != nullptr);
    REQUIRE(other->Issues().Size() == 2);
    CHECK(other->Issues()[0].issue == IkBindIssue::MissingBone);
    CHECK(other->Issues()[0].name == limbs.scene.Intern("RightHand"));
    CHECK(other->Issues()[0].solver == IkRigBindIssue::NoSolver && !other->Issues()[0].isResting);
    CHECK(other->Issues()[1].issue == IkBindIssue::GoalWithoutBone);
    CHECK(other->Issues()[1].name == limbs.hand);
    CHECK(other->Issues()[1].solver == 0 && other->Issues()[1].isResting);
    REQUIRE(other->GoalBones().Size() == 1 && other->GoalIndices()[0] == 1);

    CHECK(limbs.runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    REQUIRE(limbs.runner.Bind(other));
    CHECK(limbs.runner.Binding() == other.Get());
    CHECK(limbs.runner.SetGoal(At(limbs.foot, limbs.Start(Foot) + FootStep)));
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand), Reached));
    CHECK(NearPoint(limbs.Now(Foot), limbs.Start(Foot) + FootStep, Reached));
    // 본이 없는 목표도 값은 갖는다.
    const Vec3d moved = limbs.Start(Hand) + HandStep * 0.5;
    CHECK(limbs.runner.SetGoal(At(limbs.hand, moved)));
    REQUIRE(limbs.runner.Bind(limbs.binding));
    REQUIRE(CopyPose(limbs.scene.body, limbs.local));
    CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
    CHECK(NearPoint(limbs.Now(Hand), moved, Reached));
    CHECK(NearPoint(limbs.Now(Foot), limbs.Start(Foot) + FootStep, Reached));
}

TEST(IkRigRunner_KeepsTheOldBindingWithoutMemory) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    const auto other = limbs.scene.BindTo(limbs.made, limbs.scene.body);
    REQUIRE(other.Get() != nullptr);
    test::NFailAllocator failing(limbs.scene.env.allocator);
    IkRigRunner probe(failing);
    REQUIRE(probe.Bind(limbs.binding));
    CHECK(probe.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    const uint64 attempts = failing.Attempts();
    CHECK(attempts > 0);
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto bound = probe.Bind(other);
        failing.DisableFailure();
        if (bound) {
            break;
        }

        ++failures;
        CHECK(bound.Error() == ErrorCode::OutOfMemory);
        CHECK(probe.Binding() == limbs.binding.Get());
        REQUIRE(CopyPose(limbs.scene.body, limbs.local));
        CHECK(probe.Solve({}, limbs.local.View()).isChanged);
        CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand) + HandStep, Reached));
    }

    CHECK(failures > 3);
    CHECK(probe.Bind(other));
    CHECK(probe.Binding() == other.Get());
}

TEST(IkRigRunner_SolvesWithoutAllocating) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    test::NFailAllocator counting(limbs.scene.env.allocator);
    IkRigRunner runner(counting);
    REQUIRE(runner.Bind(limbs.binding));
    counting.FailFromAttempt(1);
    for (int32 frame = 0; frame < 3; ++frame) {
        REQUIRE(CopyPose(limbs.scene.body, limbs.local));
        CHECK(runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep * (0.3 * frame + 0.1))));
        CHECK(runner.Solve({}, limbs.local.View()).isChanged);
        // 같은 것을 다시 연결하는 일도 값싸다.
        CHECK(runner.Bind(limbs.binding));
    }

    runner.ClearGoals();
    runner.Forget();
    CHECK(counting.Attempts() == 0);
    counting.DisableFailure();
}

// 계산하지 않는 본의 칸은 읽지도 쓰지도 않는다. 끝 본이 빠진 솔버만 쉬고, 돌아오면 다시 돈다.
TEST(IkRigRunner_SolvesOnlyTheRequiredBones) {
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    CHECK(limbs.runner.SetGoal(At(limbs.hand, limbs.Start(Hand) + HandStep)));
    CHECK(limbs.runner.SetGoal(At(limbs.foot, limbs.Start(Foot) + FootStep)));
    Array<uint16> evaluated(limbs.scene.env.allocator);
    for (uint16 bone = 0; bone < BodyBone::Count; ++bone) {
        if (bone != Hand) {
            REQUIRE(evaluated.TryPushBack(bone));
        }
    }

    const float bad = platform::PlatformMath::QuietNaN<float>();
    Transform3f hole;
    hole.translation = Vec3(bad, bad, bad);
    for (const bool isNear : {false, true, false}) {
        REQUIRE(CopyPose(limbs.scene.body, limbs.local));
        if (isNear) {
            CHECK(limbs.runner.Solve({}, limbs.local.View()).isChanged);
            CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand) + HandStep, Reached));
            continue;
        }

        limbs.local[Hand] = hole;
        const IkRigSolveResult result =
            limbs.runner.Solve({}, limbs.local.View(), evaluated.View());
        CHECK(result.isChanged && result.rejectedSolver == IkRigSolveResult::NoSolver);
        CHECK(memcmp(&limbs.local[Hand], &hole, sizeof(hole)) == 0);
        limbs.local[Hand] = limbs.scene.body.local[Hand];
        CHECK(NearPoint(limbs.Now(Hand), limbs.Start(Hand), Reached));
        CHECK(NearPoint(limbs.Now(Foot), limbs.Start(Foot) + FootStep, Reached));
    }
}

// 다리가 굽었던 쪽을 기억하는 것은 캐릭터마다 따로다.
TEST(IkRigRunner_KeepsMemoryPerCharacter) {
    RigScene scene;
    REQUIRE(scene.ready);
    TestRig leg;
    for (const StringView name : {"LeftThigh", "LeftCalf", "LeftFoot"}) {
        const int32 parent = static_cast<int32>(leg.boneNames.Size()) - 1;
        REQUIRE(leg.boneNames.TryPushBack(scene.Intern(name)));
        REQUIRE(leg.parents.TryPushBack(parent));
        REQUIRE(leg.local.TryPushBack(Transform3f::Identity()));
        leg.local.View().Last().translation = Vec3(0.0f, 0.0f, parent < 0 ? 100.0f : -50.0f);
    }

    leg.rawBoneCount = 3;
    scene.AddGoal("foot", "LeftFoot");
    auto* const limb = scene.AddSolver<LimbIkSolverDefinition>();
    REQUIRE(limb != nullptr);
    limb->settings.startBone = scene.Intern("LeftThigh");
    limb->settings.endBone = scene.Intern("LeftFoot");
    limb->settings.goal = scene.Intern("foot");
    limb->settings.options.hingeAxis = IkAxis::Y;
    const auto made = scene.Build();
    REQUIRE(scene.ready && made.Get() != nullptr);
    const auto binding = scene.BindTo(made, leg);
    REQUIRE(binding.Get() != nullptr);
    IkRigRunner first(scene.env.allocator);
    IkRigRunner second(scene.env.allocator);
    Array<Transform3f> local(scene.env.allocator);
    for (IkRigRunner* const runner : {&first, &second}) {
        REQUIRE(runner->Bind(binding));
        CHECK(runner->SetGoal(At(scene.Intern("foot"), Vec3d(0.0, 0.0, 30.0))));
    }

    // 무릎이 간 쪽(x)이다.
    const auto knee = [&](IkRigRunner& runner, bool isBent, bool updatesMemory) noexcept {
        CHECK(CopyPose(leg, local));
        local[1].translation.x = isBent ? 20.0f : 0.0f;
        local[2].translation.x = isBent ? -20.0f : 0.0f;
        IkRigSolveInput input;
        input.updatesMemory = updatesMemory;
        CHECK(runner.Solve(input, local.View()).isChanged);
        return Posed(binding->Hierarchy(), local.View(), scene.env.allocator).At(1).x;
    };

    CHECK(knee(first, true, false) > 1.0);
    CHECK(knee(first, false, true) < -1.0);
    CHECK(knee(first, true, true) > 1.0);
    CHECK(knee(first, false, true) > 1.0);
    CHECK(knee(second, false, true) < -1.0);
    CHECK(knee(first, false, true) > 1.0);
    // 같은 것을 다시 연결하면 기억이 남고, 지우면 없어진다.
    REQUIRE(first.Bind(binding));
    CHECK(knee(first, false, true) > 1.0);
    first.Forget();
    CHECK(knee(first, false, true) < -1.0);

    // 다른 것을 연결해도 없어진다. 목표는 남는다.
    CHECK(knee(first, true, true) > 1.0);
    const auto other = scene.BindTo(made, leg);
    REQUIRE(other.Get() != nullptr);
    REQUIRE(first.Bind(other));
    CHECK(knee(first, false, true) < -1.0);

    // 옮기면 연결과 목표와 기억이 함께 간다. 받는 쪽의 목표는 미리 지워 둔다.
    CHECK(knee(first, true, true) > 1.0);
    second.ClearGoals();
    second = Move(first);
    CHECK(second.Binding() == other.Get());
    CHECK(knee(second, false, true) > 1.0);
}

// 연결 하나를 두 캐릭터가 두 스레드에서 함께 쓴다. 혼자 풀 때와 비트까지 같아야 한다.
TEST(IkRigRunner_SharesTheBindingBetweenThreads) {
    constexpr uint32 ThreadCount = 2;
    constexpr int32 FrameCount = 40;
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    auto* const full = limbs.scene.AddSolver<FullBodyIkSolverDefinition>();
    REQUIRE(full != nullptr);
    full->settings.rootBone = limbs.scene.Intern("Pelvis");
    FullBodyIkGoal reach;
    reach.goal = limbs.hand;
    REQUIRE(full->settings.goals.TryPushBack(reach));
    const auto made = limbs.scene.Build();
    REQUIRE(made.Get() != nullptr);
    const auto binding = limbs.scene.BindTo(made, limbs.scene.body);
    REQUIRE(binding.Get() != nullptr && binding->Solvers().Size() == 3);

    struct Character {
        explicit Character(Allocator& allocator) noexcept
            : runner(allocator), local(allocator), poses(allocator) {
        }

        void Run() noexcept {
            for (int32 frame = 0; frame < FrameCount && isGood; ++frame) {
                local.Clear();
                isGood = local.TryAppend(input).IsOk() &&
                         runner.SetGoal(At(hand, start + step * (0.05 * frame))).IsOk();
                (void)runner.Solve({}, local.View());
                isGood = isGood && poses.TryAppend(local.View()).IsOk();
            }
        }

        static void Entry(void* context) noexcept {
            static_cast<Character*>(context)->Run();
        }

        IkRigRunner runner;
        Array<Transform3f> local;
        // 프레임마다의 결과다.
        Array<Transform3f> poses;
        Span<const Transform3f> input;
        Name hand;
        Vec3d start;
        Vec3d step;
        bool isGood = true;
    };

    Allocator& allocator = limbs.scene.env.allocator;
    Character together[ThreadCount] = {Character(allocator), Character(allocator)};
    Character alone[ThreadCount] = {Character(allocator), Character(allocator)};
    for (uint32 index = 0; index < ThreadCount; ++index) {
        for (Character* const character : {&together[index], &alone[index]}) {
            REQUIRE(character->runner.Bind(binding));
            character->input = limbs.scene.body.local.View();
            character->hand = limbs.hand;
            character->start = limbs.Start(Hand);
            character->step = index == 0 ? HandStep : FootStep;
        }

        alone[index].Run();
    }

    platform::Thread threads[ThreadCount];
    for (uint32 index = 0; index < ThreadCount; ++index) {
        REQUIRE(threads[index].Start(&Character::Entry, &together[index]) ==
                platform::ThreadStatus::Success);
    }

    for (platform::Thread& thread : threads) {
        REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    }

    for (uint32 index = 0; index < ThreadCount; ++index) {
        CHECK(together[index].isGood && alone[index].isGood);
        CHECK(together[index].poses.Size() == FrameCount * BodyBone::Count);
        CHECK(SamePose(together[index].poses.View(), alone[index].poses.View()));
        CHECK(!SamePose(together[index].local.View(), limbs.scene.body.local.View()));
    }

    CHECK(!SamePose(together[0].local.View(), together[1].local.View()));
}

// 실행 사본 하나를 두 스레드가 저마다의 메시에 함께 연결한다.
TEST(IkRigRunner_BindsTheTemplateFromThreads) {
    constexpr uint32 ThreadCount = 2;
    constexpr int32 BindCount = 50;
    TwoLimbs limbs;
    REQUIRE(limbs.ready);
    TestRig shifted;
    REQUIRE(ShiftBones(limbs.scene, shifted));
    struct Binder {
        static void Entry(void* context) noexcept {
            Binder& self = *static_cast<Binder*>(context);
            for (int32 count = 0; count < BindCount && self.isGood; ++count) {
                auto bound = BindIkRig(self.made, self.input, self.allocator);
                self.isGood = bound && bound.Value()->Solvers().Size() == 2 &&
                              bound.Value()->Issues().IsEmpty();
            }
        }

        SystemAllocator allocator;
        SharedPtr<const IkRigTemplate> made;
        IkHierarchyInput input;
        bool isGood = true;
    };

    Binder binders[ThreadCount];
    binders[0].input = RigScene::InputOf(limbs.scene.body);
    binders[1].input = RigScene::InputOf(shifted);
    platform::Thread threads[ThreadCount];
    for (uint32 index = 0; index < ThreadCount; ++index) {
        binders[index].made = limbs.made;
        REQUIRE(threads[index].Start(&Binder::Entry, &binders[index]) ==
                platform::ThreadStatus::Success);
    }

    for (uint32 index = 0; index < ThreadCount; ++index) {
        REQUIRE(threads[index].Join() == platform::ThreadStatus::Success);
        CHECK(binders[index].isGood);
    }
}

// 전신 솔버는 뺀 본을 풀지 않는다.
TEST(IkRigRunner_KeepsExcludedBonesWithTheirParent) {
    for (const bool isExcluded : {false, true}) {
        RigScene scene;
        REQUIRE(scene.ready);
        scene.AddGoal("hand", "RightHand");
        auto* const full = scene.AddSolver<FullBodyIkSolverDefinition>();
        REQUIRE(full != nullptr);
        full->settings.rootBone = scene.Intern("Pelvis");
        FullBodyIkGoal reach;
        reach.goal = scene.Intern("hand");
        // 뿌리를 붙들어 두어야 등뼈가 굽는다.
        full->settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
        REQUIRE(full->settings.goals.TryPushBack(reach));
        REQUIRE(scene.Rig().excludedBones.TryPushBack(scene.Intern("NotInThisMesh")));
        REQUIRE(!isExcluded || scene.Rig().excludedBones.TryPushBack(scene.Intern("Chest")));
        const auto made = scene.Build();
        REQUIRE(made.Get() != nullptr);
        const auto binding = scene.BindTo(made, scene.body);
        REQUIRE(binding.Get() != nullptr);
        CHECK(binding->Issues().IsEmpty());
        IkRigRunner runner(scene.env.allocator);
        REQUIRE(runner.Bind(binding));
        const Vec3d hand = scene.body.Position(Hand);
        CHECK(runner.SetGoal(At(scene.Intern("hand"), hand + Vec3d(40.0, 20.0, 30.0))));
        Array<Transform3f> local(scene.env.allocator);
        REQUIRE(CopyPose(scene.body, local));
        CHECK(runner.Solve({}, local.View()).isChanged);
        const Transform3f& before = scene.body.local[BodyBone::Chest];
        const Transform3f& after = local[BodyBone::Chest];
        CHECK(NearRotation(Quatd(before.rotation), Quatd(after.rotation), 1.0e-4) == isExcluded);
    }
}

} // namespace rocks
