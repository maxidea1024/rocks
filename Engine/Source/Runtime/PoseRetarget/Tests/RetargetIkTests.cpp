#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/BlendToSourceGoalStep.h"
#include "../Private/ChainGoalStep.h"
#include "../Private/OffsetGoalStep.h"
#include "../Private/ScaleGoalStep.h"
#include "../Private/WeaponGoalStep.h"
#include "RetargetIkScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// IK step의 켜고 끄기, 연결의 까닭, 메모리다(Docs/Design/PoseRetarget 4.1절). 목표의 식은
// RetargetUeGoalTests가 본다.
namespace rocks::retarget_ik_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

// 목표를 고치지 않고, 부른 것만 세는 step이다.
struct GoalProbeLog {
    bool binds = true;
    bool moves = true;
    uint32 boneMoves = 0;
    uint32 runs = 0;
    uint32 forgets = 0;
    // Run이 모든 목표의 자리를 이것으로 바꾼다.
    bool breaksGoals = false;
};

class GoalProbe final : public RetargetGoalStep {
public:
    explicit GoalProbe(GoalProbeLog& log) noexcept : log_(log) {
    }

    static Result<UniquePtr<RetargetGoalStep>> Make(GoalProbeLog& log,
                                                    Allocator& allocator) noexcept {
        using Made = Result<UniquePtr<RetargetGoalStep>>;
        auto made = UniquePtr<GoalProbe>::TryMake(allocator, log);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        return Make(log_, allocator);
    }

    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override {
        if (!log_.binds) {
            context.Report(Issue::InvalidSetting);
        }

        return Result<bool>::Success(log_.binds);
    }

    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override {
        class Work final : public RetargetStepWork {
        public:
            explicit Work(GoalProbeLog& log) noexcept : log_(log) {
            }

            void Forget() noexcept override {
                ++log_.forgets;
            }

        private:
            GoalProbeLog& log_;
        };

        using Made = Result<UniquePtr<RetargetStepWork>>;
        auto made = UniquePtr<Work>::TryMake(allocator, log_);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    bool MoveBones(RetargetFrame&, RetargetStepWork&) const noexcept override {
        ++log_.boneMoves;
        return log_.moves;
    }

    void Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept override {
        ++log_.runs;
        for (RetargetGoal& goal : frame.goals) {
            if (log_.breaksGoals) {
                goal.position.x = static_cast<double>(NotANumber);
            }
        }
    }

private:
    GoalProbeLog& log_;
};

RetargetIkChainSettings For(IkScene& scene, StringView chain) noexcept {
    RetargetIkChainSettings settings;
    settings.chain = scene.Intern(chain);
    return settings;
}

const RetargetBindIssue* FindIssue(const IkScene& scene, Issue kind) noexcept {
    for (const RetargetBindIssue& issue : scene.binding->Issues()) {
        if (issue.kind == kind) {
            return &issue;
        }
    }

    return nullptr;
}

// 대상의 모든 본이 IK 앞의 자리에 있는지다.
bool IsUntouched(const IkScene& scene) noexcept {
    return NearPose(scene.before.View(), scene.result.View(), 1.0e-3, 1.0e-4);
}

double MoveOf(IkScene& scene, StringView bone) noexcept {
    const uint32 index = scene.target.Find(bone);
    return Distance(scene.before[index].translation, scene.result[index].translation);
}

} // namespace

// 같은 몸끼리는 목표가 이미 손과 발에 있다.
TEST(RetargetIk_SameBodyKeepsThePose) {
    IkScene scene(11);
    scene.AddLimbGoals();
    // 대상을 원본과 같은 몸으로 바꾼다.
    scene.target.boneNames.Clear();
    scene.target.parents.Clear();
    scene.target.reference.Clear();
    REQUIRE(scene.target.boneNames.TryAppend(scene.source.boneNames.View()));
    REQUIRE(scene.target.parents.TryAppend(scene.source.parents.View()));
    REQUIRE(scene.target.reference.TryAppend(scene.source.reference.View()));
    scene.target.ResetPose();
    REQUIRE(scene.BindWithIk());
    for (uint32 round = 0; round < 10; ++round) {
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        CHECK(IsUntouched(scene));
        CHECK(scene.reach.enabledGoals == 4);
    }
}

// 원본이 리타깃 pose면 목표도 대상의 리타깃 pose에 있다.
TEST(RetargetIk_ReferenceGivesReference) {
    IkScene scene(12);
    scene.AddLimbGoals();
    REQUIRE(scene.BindWithIk());
    (void)scene.Run();
    const Array<Transform3d> expected = scene.target.ComponentOf(scene.target.reference.View());
    // 엉덩이의 폭이 다르면 발의 자리는 다르다. 방향과 다리의 길이가 같으므로 시작 본에서 잰다.
    for (const Limb& limb : Limbs) {
        const uint32 start = scene.target.Find(limb.start);
        const uint32 end = scene.target.Find(limb.end);
        CHECK(ik_test::NearRotation(expected[end].rotation, scene.result[end].rotation, 1.0e-4));
        const double wanted = Distance(expected[start].translation, expected[end].translation);
        const double got = Distance(scene.result[start].translation, scene.result[end].translation);
        CHECK(math::Abs(wanted - got) < 1.0e-3);
    }
}

// 본에서 기본 목표까지 가는 비율과, 풀 때의 세기다.
TEST(RetargetIk_BlendsFromTheBone) {
    Vec3d whole;
    Vec3d wholeStart;
    for (uint32 round = 0; round < 5; ++round) {
        IkScene scene(13);
        scene.AddLimbGoals();
        RetargetIkChainSettings hand = For(scene, "arm_l");
        float expected = 1.0f;
        switch (round) {
        case 1:
            hand.positionAlpha = 0.25f;
            hand.rotationAlpha = 0.0f;
            expected = 0.25f;
            break;
        case 2:
            hand.overridesGoalAlpha = true;
            hand.goalPositionAlpha = 0.5f;
            hand.goalRotationAlpha = 0.0f;
            expected = 0.5f;
            break;
        case 3:
            // 둘은 곱해진다.
            hand.positionAlpha = 0.5f;
            hand.overridesGoalAlpha = true;
            hand.goalPositionAlpha = 0.5f;
            expected = 0.25f;
            break;
        case 4:
            // 덮지 않으면 세기의 값은 쓰지 않는다. 범위를 벗어난 값은 끝으로 맞춘다.
            hand.goalPositionAlpha = 0.5f;
            hand.positionAlpha = 3.0f;
            hand.rotationAlpha = -1.0f;
            break;
        default:
            break;
        }

        REQUIRE(scene.chainSettings.TryPushBack(hand));
        REQUIRE(scene.BindWithIk());
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        const uint32 bone = scene.target.Find("hand_l");
        if (round == 0) {
            whole = scene.result[bone].translation;
            wholeStart = scene.before[bone].translation;
            CHECK(Distance(whole, wholeStart) > 1.0);
        }

        CHECK(ik_test::NearPoint(Lerp(wholeStart, whole, static_cast<double>(expected)),
                                 scene.result[bone].translation, 1.0e-3));
        if (round == 1 || round == 2 || round == 4) {
            CHECK(ik_test::NearRotation(scene.before[bone].rotation, scene.result[bone].rotation,
                                        1.0e-4));
        }
    }
}

// 끈 사슬의 목표는 없는 것처럼 풀고, 사슬이 없는 목표는 본의 자리를 붙든다.
TEST(RetargetIk_TurnsChainsOff) {
    IkScene scene(14);
    scene.AddLimbGoals();
    IkRigGoal head;
    head.name = scene.Intern("goal_head");
    head.bone = scene.Intern("head");
    REQUIRE(scene.goals.TryPushBack(head));
    RetargetIkChainSettings off = For(scene, "leg_r");
    off.isEnabled = false;
    REQUIRE(scene.chainSettings.TryPushBack(off));
    // 켜고 끄는 것은 앞의 것이 이긴다.
    REQUIRE(scene.chainSettings.TryPushBack(For(scene, "leg_r")));
    OffsetGoalStepSettings offset(scene.allocator);
    OffsetGoalSettings up;
    up.chain = scene.Intern("leg_r");
    up.globalOffset = Vec3(0, 0, 50);
    REQUIRE(offset.chains.TryPushBack(up));
    scene.AddGoalStep(OffsetGoalStep::Make(offset, scene.allocator));
    REQUIRE(scene.BindWithIk());
    CHECK(scene.binding->Issues().IsEmpty());
    scene.PoseSource();
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    // 손 둘, 왼발, 머리다.
    CHECK(scene.reach.enabledGoals == 4);
    CHECK(MoveOf(scene, "toe_r") < 1.0e-3);
    CHECK(MoveOf(scene, "head") < 1.0e-3);
    CHECK(MoveOf(scene, "toe_l") > 0.1);
}

// 모든 목표 step은 꺼진 목표를 건드리지 않는다. 계산하지 않는 본의 목표도 꺼진다.
TEST(RetargetIk_SkipsBonesThatAreNotEvaluated) {
    IkScene scene(15);
    scene.AddLimbGoals();
    ChainGoalStepSettings chains(scene.allocator);
    BlendToSourceGoalStepSettings blend(scene.allocator);
    OffsetGoalStepSettings offset(scene.allocator);
    ScaleGoalStepSettings scale(scene.allocator);
    for (const Limb& limb : Limbs) {
        BlendToSourceGoalSettings toSource;
        toSource.chain = scene.Intern(limb.chain);
        toSource.blendToSource = 0.5f;
        OffsetGoalSettings moved;
        moved.chain = toSource.chain;
        moved.localOffset = Vec3(1, 2, 3);
        ScaleGoalSettings scaled;
        scaled.chain = toSource.chain;
        scaled.scaleAlongChain = 0.9f;
        REQUIRE(blend.chains.TryPushBack(toSource));
        REQUIRE(offset.chains.TryPushBack(moved));
        REQUIRE(scale.chains.TryPushBack(scaled));
    }

    WeaponGoalStepSettings weapon;
    weapon.leftHandBone = scene.Intern("hand_l");
    weapon.rightHandBone = scene.Intern("hand_r");
    weapon.ikHandGunBone = scene.Intern("finger_r");
    weapon.leftIkHandBone = scene.Intern("finger_l");
    weapon.rightIkHandBone = scene.Intern("head");
    scene.AddGoalStep(ChainGoalStep::Make(chains, scene.allocator));
    scene.AddGoalStep(BlendToSourceGoalStep::Make(blend, scene.allocator));
    scene.AddGoalStep(OffsetGoalStep::Make(offset, scene.allocator));
    scene.AddGoalStep(ScaleGoalStep::Make(scale, scene.allocator));
    scene.AddGoalStep(WeaponGoalStep(weapon, scene.allocator).CloneUnbound(scene.allocator));
    REQUIRE(scene.BindWithIk());
    scene.PoseSource();
    // 오른손과 그 아래, 왼쪽 손가락을 뺀다.
    const uint32 hand = scene.target.Find("hand_r");
    Array<uint16> evaluated(scene.allocator);
    for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
        if (bone != hand && bone != scene.target.Find("finger_r") &&
            bone != scene.target.Find("finger_l")) {
            REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
        }
    }

    const Array<Transform3f> component = scene.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    const Transform3f untouched(Quat::Identity(), Vec3(7, 8, 9), Vec3::One());
    scene.local[hand] = untouched;
    CHECK(scene.runner.Run(input, scene.local.View(), evaluated.View()).rejectedStep ==
          RetargetResult::None);
    CHECK(scene.reach.enabledGoals == 3);
    CHECK(scene.local[hand].translation == untouched.translation);
}

// 목표가 사슬의 끝이 아니면 알리지만 돈다. 사슬의 시작을 계산하지 않으면 그 목표만 끈다.
TEST(RetargetIk_UsesGoalsAwayFromTheChainEnd) {
    IkScene scene(16);
    scene.AddGoal("arm_l", "elsewhere", "head");
    REQUIRE(scene.BindWithIk());
    CHECK(scene.CountIssues(Issue::GoalNotOnChainEnd, "arm_l") == 1);
    CHECK(!scene.binding->Issues()[0].isResting);
    scene.PoseSource();
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    CHECK(MoveOf(scene, "head") > 1.0);

    Array<uint16> evaluated(scene.allocator);
    for (uint32 bone = 0; bone < scene.target.Find("clavicle_l"); ++bone) {
        REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
    }

    const Array<Transform3f> component = scene.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    CHECK(scene.runner.Run(input, scene.local.View(), evaluated.View()).rejectedStep ==
          RetargetResult::None);
    CHECK(scene.reach.enabledGoals == 0);
}

// IK를 끄면 풀지 않고 기억을 지운다. 본 옮기기는 한다.
TEST(RetargetIk_TurnsTheWholeIkOff) {
    IkScene scene(17);
    GoalProbeLog probe;
    scene.AddLimbGoals();
    scene.AddGoalStep(GoalProbe::Make(probe, scene.allocator));
    REQUIRE(scene.BindWithIk());
    scene.PoseSource();
    const Array<Transform3f> component = scene.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    input.deltaSeconds = 0.1;
    (void)scene.Run(input);
    CHECK(scene.reach.solves == 1);
    CHECK(scene.reach.updatesMemory);
    CHECK(probe.runs == 1);
    CHECK(probe.boneMoves == 1);
    CHECK(scene.reach.forgets == 0);
    CHECK(probe.forgets == 0);

    input.isIkEnabled = false;
    CHECK(scene.Run(input).rejectedStep == RetargetResult::None);
    CHECK(IsUntouched(scene));
    CHECK(scene.reach.solves == 1);
    CHECK(probe.runs == 1);
    CHECK(probe.boneMoves == 2);
    CHECK(scene.reach.forgets == 1);
    CHECK(probe.forgets == 1);

    // 지난 시간이 없으면 솔버의 기억을 바꾸지 않는다.
    input.isIkEnabled = true;
    input.deltaSeconds = 0.0;
    (void)scene.Run(input);
    CHECK(scene.reach.solves == 2);
    CHECK(!scene.reach.updatesMemory);

    scene.runner.Forget();
    CHECK(scene.reach.forgets == 2);
    CHECK(probe.forgets == 2);
}

TEST(RetargetIk_RestsGoalStepsAboveTheirLod) {
    IkScene scene(18);
    GoalProbeLog low;
    GoalProbeLog always;
    scene.AddLimbGoals();
    scene.AddGoalStep(GoalProbe::Make(low, scene.allocator), 1);
    scene.AddGoalStep(GoalProbe::Make(always, scene.allocator));
    REQUIRE(scene.BindWithIk());
    const Array<Transform3f> component = scene.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    for (const uint32 lod : {0u, 1u, 2u, 3u}) {
        input.lod = lod;
        (void)scene.Run(input);
    }

    CHECK(low.runs == 2);
    CHECK(low.boneMoves == 2);
    CHECK(low.forgets == 2);
    CHECK(always.runs == 4);
    CHECK(always.boneMoves == 4);
    CHECK(always.forgets == 0);
}

// 쉬는 목표 step은 빠지고, 까닭에는 목록에서의 번호가 남는다.
TEST(RetargetIk_ReportsRestingGoalSteps) {
    IkScene scene(19);
    GoalProbeLog resting;
    GoalProbeLog running;
    resting.binds = false;
    scene.AddLimbGoals();
    // 목표를 만들지 않는 사슬만 적은 step이다.
    OffsetGoalStepSettings offset(scene.allocator);
    OffsetGoalSettings spine;
    spine.chain = scene.Intern("spine");
    spine.globalOffset = Vec3(0, 0, 5);
    REQUIRE(offset.chains.TryPushBack(spine));
    REQUIRE(scene.chainSettings.TryPushBack(For(scene, "head")));
    scene.AddGoalStep(GoalProbe::Make(running, scene.allocator));
    scene.AddGoalStep(GoalProbe::Make(resting, scene.allocator));
    scene.AddGoalStep(OffsetGoalStep::Make(offset, scene.allocator));
    REQUIRE(scene.BindWithIk());
    const Span<const RetargetBindIssue> issues = scene.binding->Issues();
    REQUIRE(issues.Size() == 3);
    CHECK(issues[0].kind == Issue::ChainWithoutGoal);
    CHECK(issues[0].name == scene.Intern("head"));
    CHECK(issues[0].goalStep == RetargetBindIssue::NoStep);
    CHECK(!issues[0].isResting);
    CHECK(issues[1].kind == Issue::InvalidSetting);
    CHECK(issues[1].goalStep == 1);
    CHECK(issues[1].isResting);
    CHECK(issues[2].kind == Issue::ChainWithoutGoal);
    CHECK(issues[2].name == scene.Intern("spine"));
    CHECK(issues[2].goalStep == 2);
    CHECK(issues[2].isResting);
    for (const RetargetBindIssue& issue : issues) {
        // 골반, 사슬, 보는 step 다음이다.
        CHECK(issue.step == 3);
    }

    (void)scene.Run();
    CHECK(running.runs == 1);
    CHECK(resting.runs == 0);
    CHECK(resting.boneMoves == 0);
}

// 메시에 없는 목표와 쉬는 솔버를 옮겨 적는다.
TEST(RetargetIk_ReportsTheRig) {
    IkScene scene(20);
    scene.AddGoal("arm_l", "lost", "tentacle");
    scene.AddGoal("arm_r", "hand", "hand_r");
    scene.NameGoal("leg_l", "unknown");
    scene.reach.binds = false;
    REQUIRE(scene.BindWithIk());
    const Span<const RetargetBindIssue> issues = scene.binding->Issues();
    REQUIRE(issues.Size() == 4);
    CHECK(issues[0].kind == Issue::IkRig);
    CHECK(issues[0].ikIssue == IkBindIssue::MissingBone);
    CHECK(issues[0].ikSolver == RetargetBindIssue::NoStep);
    CHECK(!issues[0].isResting);
    CHECK(issues[1].kind == Issue::IkRig);
    CHECK(issues[1].ikIssue == IkBindIssue::ChainTooShort);
    CHECK(issues[1].ikSolver == 3);
    CHECK(issues[1].isResting);
    CHECK(scene.CountIssues(Issue::MissingGoal, "lost") == 1);
    CHECK(scene.CountIssues(Issue::MissingGoal, "unknown") == 1);
    scene.PoseSource();
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    CHECK(scene.reach.solves == 0);
    CHECK(IsUntouched(scene));
}

TEST(RetargetIk_RestsWithoutGoals) {
    IkScene scene(21);
    GoalProbeLog probe;
    scene.AddGoal("arm_l", "lost", "tentacle");
    scene.AddGoalStep(GoalProbe::Make(probe, scene.allocator));
    REQUIRE(scene.BindWithIk());
    const RetargetBindIssue* const none = FindIssue(scene, Issue::NoGoals);
    REQUIRE(none != nullptr);
    CHECK(none->isResting);
    CHECK(none->step == 3);
    CHECK(scene.binding->Issues()[0].isResting);
    (void)scene.Run();
    CHECK(probe.runs == 0);
    CHECK(IsUntouched(scene));
}

// 원본에서 자리를 구할 수 없는 사슬의 목표는 본의 자리에 있다. 원본의 끝만 보는 step은 듣는다.
TEST(RetargetIk_KeepsShortChainsOnTheBone) {
    for (const bool blends : {false, true}) {
        IkScene scene(22);
        scene.AddGoal("head", "goal_head", "head");
        ChainGoalStepSettings chains(scene.allocator);
        BlendToSourceGoalStepSettings blend(scene.allocator);
        BlendToSourceGoalSettings toSource;
        toSource.chain = scene.Intern("head");
        toSource.blendToSource = blends ? 1.0f : 0.0f;
        REQUIRE(blend.chains.TryPushBack(toSource));
        scene.AddGoalStep(ChainGoalStep::Make(chains, scene.allocator));
        scene.AddGoalStep(BlendToSourceGoalStep::Make(blend, scene.allocator));
        REQUIRE(scene.BindWithIk());
        CHECK(scene.CountIssues(Issue::ShortChain, "head") == 1);
        CHECK(scene.binding->Issues().Size() == 1);
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        CHECK(scene.reach.enabledGoals == 1);
        const Vec3d wanted = blends ? scene.SourceNow()[scene.source.Find("head")].translation
                                    : scene.before[scene.target.Find("head")].translation;
        CHECK(ik_test::NearPoint(wanted, scene.result[scene.target.Find("head")].translation,
                                 1.0e-3));
    }
}

TEST(RetargetIk_DropsSettingsThatAreNotFinite) {
    IkScene scene(23);
    scene.AddLimbGoals();
    RetargetIkChainSettings broken = For(scene, "arm_l");
    broken.rotationAlpha = NotANumber;
    REQUIRE(scene.chainSettings.TryPushBack(broken));

    ChainGoalStepSettings chains(scene.allocator);
    ChainGoalSettings chain;
    chain.chain = scene.Intern("arm_r");
    chain.extension = NotANumber;
    REQUIRE(chains.chains.TryPushBack(chain));
    BlendToSourceGoalStepSettings blend(scene.allocator);
    BlendToSourceGoalSettings toSource;
    toSource.chain = scene.Intern("arm_r");
    toSource.blendToSource = NotANumber;
    REQUIRE(blend.chains.TryPushBack(toSource));
    OffsetGoalStepSettings offset(scene.allocator);
    OffsetGoalSettings moved;
    moved.chain = scene.Intern("arm_r");
    moved.localRotationOffset = Quatd(0, 0, 0, 0);
    REQUIRE(offset.chains.TryPushBack(moved));
    ScaleGoalStepSettings scale(scene.allocator);
    scale.alpha = NotANumber;
    WeaponGoalStepSettings weapon;
    weapon.weaponScale = NotANumber;
    scene.AddGoalStep(ChainGoalStep::Make(chains, scene.allocator));
    scene.AddGoalStep(BlendToSourceGoalStep::Make(blend, scene.allocator));
    scene.AddGoalStep(OffsetGoalStep::Make(offset, scene.allocator));
    scene.AddGoalStep(ScaleGoalStep::Make(scale, scene.allocator));
    scene.AddGoalStep(WeaponGoalStep(weapon, scene.allocator).CloneUnbound(scene.allocator));
    REQUIRE(scene.BindWithIk());
    CHECK(scene.CountIssues(Issue::InvalidSetting, "arm_l") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "arm_r") == 3);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "") == 2);
    uint32 resting = 0;
    for (const RetargetBindIssue& issue : scene.binding->Issues()) {
        resting += issue.isResting ? 1 : 0;
    }

    // 사슬에서 다시 만드는 step만 나머지 사슬로 돈다.
    CHECK(resting == 4);
    scene.PoseSource();
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    CHECK(scene.reach.enabledGoals == 3);
    CHECK(MoveOf(scene, "hand_l") < 1.0e-3);
}

// 유한하지 않은 목표는 버리고 본의 자리에 둔다. 앞 프레임의 목표를 쓰지 않는다.
TEST(RetargetIk_RejectsGoalsThatAreNotFinite) {
    IkScene scene(24);
    GoalProbeLog probe;
    scene.AddLimbGoals();
    scene.AddGoalStep(GoalProbe::Make(probe, scene.allocator));
    REQUIRE(scene.BindWithIk());
    scene.PoseSource();
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    CHECK(!IsUntouched(scene));
    probe.breaksGoals = true;
    CHECK(scene.Run().rejectedStep == 3);
    CHECK(IsUntouched(scene));
    probe.breaksGoals = false;
    CHECK(scene.Run().rejectedStep == RetargetResult::None);

    probe.moves = false;
    CHECK(scene.Run().rejectedStep == 3);
    CHECK(!IsUntouched(scene));
    probe.moves = true;
    scene.reach.rejects = true;
    CHECK(scene.Run().rejectedStep == 3);
    CHECK(IsUntouched(scene));
}

// 솔버는 리타깃 pose가 아니라 메시의 기준 pose에 연결한다.
TEST(RetargetIk_BindsTheRigToTheMeshReference) {
    IkScene scene(25);
    scene.AddLimbGoals();
    scene.Rig(RetargetSide::Target).pose.pelvisOffset = Vec3(0, 0, 25);
    REQUIRE(scene.BindWithIk());
    const Array<Transform3d> mesh = scene.target.ComponentOf(scene.target.reference.View());
    CHECK(Distance(scene.reach.referencePelvis, mesh[1].translation) < 1.0e-3);
    CHECK(Distance(scene.binding->Target().PoseComponent(1).translation, mesh[1].translation) >
          24.0);
}

// 하나의 실행 사본을 두 번 연결해도 서로 상관없다.
TEST(RetargetIk_BindsTheTemplateTwice) {
    IkScene scene(26);
    GoalProbeLog probe;
    scene.AddLimbGoals();
    scene.AddGoalStep(GoalProbe::Make(probe, scene.allocator));
    REQUIRE(scene.BindWithIk());
    auto again =
        BindRetarget(scene.retarget, {scene.source.Input(), scene.target.Input()}, scene.allocator);
    REQUIRE(again.IsOk());
    scene.PoseSource();
    (void)scene.Run();
    const Array<Transform3d> first = Move(scene.result);
    scene.binding = Move(again.Value());
    REQUIRE(scene.runner.Bind(scene.binding));
    (void)scene.Run();
    CHECK(NearPose(first.View(), scene.result.View(), 1.0e-9, 1.0e-3));
    CHECK(probe.runs == 2);
}

TEST(RetargetIk_FailsWithoutMemory) {
    IkScene scene(27);
    GoalProbeLog probe;
    GoalProbeLog resting;
    resting.binds = false;
    scene.AddLimbGoals();
    scene.AddGoal("spine", "lost", "tentacle");
    OffsetGoalStepSettings offset(scene.allocator);
    OffsetGoalSettings moved;
    moved.chain = scene.Intern("arm_l");
    moved.globalOffset = Vec3(1, 0, 0);
    REQUIRE(offset.chains.TryPushBack(moved));
    WeaponGoalStepSettings weapon;
    weapon.leftWeaponBone = scene.Intern("finger_l");
    REQUIRE(scene.chainSettings.TryPushBack(For(scene, "head")));
    ChainGoalStepSettings chains(scene.allocator);
    scene.AddGoalStep(ChainGoalStep::Make(chains, scene.allocator));
    scene.AddGoalStep(OffsetGoalStep::Make(offset, scene.allocator));
    scene.AddGoalStep(WeaponGoalStep(weapon, scene.allocator).CloneUnbound(scene.allocator));
    scene.AddGoalStep(GoalProbe::Make(probe, scene.allocator));
    scene.AddGoalStep(GoalProbe::Make(resting, scene.allocator));
    REQUIRE(scene.BindWithIk());
    const RetargetBindInput input{scene.source.Input(), scene.target.Input()};

    // 연결과 실행기를 함께 센다.
    const auto make = [&](Allocator& allocator) noexcept {
        auto binding = BindRetarget(scene.retarget, input, allocator);
        if (!binding) {
            return binding.Error();
        }

        RetargetRunner runner(allocator);
        auto bound = runner.Bind(Move(binding.Value()));
        return bound ? ErrorCode::None : bound.Error();
    };
    test::NFailAllocator failing(scene.allocator);
    CHECK(make(failing) == ErrorCode::None);
    const uint64 attempts = failing.Attempts();
    CHECK(attempts > 60);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        test::NFailAllocator limited(scene.allocator);
        limited.FailOnAttempt(attempt);
        CHECK(make(limited) == ErrorCode::OutOfMemory);
    }
}

TEST(RetargetIk_MakesStepsWithoutMemory) {
    IkScene scene(28);
    ChainGoalStepSettings chains(scene.allocator);
    REQUIRE(chains.chains.TryPushBack({}));
    BlendToSourceGoalStepSettings blend(scene.allocator);
    REQUIRE(blend.chains.TryPushBack({}));
    OffsetGoalStepSettings offset(scene.allocator);
    REQUIRE(offset.chains.TryPushBack({}));
    ScaleGoalStepSettings scale(scene.allocator);
    REQUIRE(scale.chains.TryPushBack({}));
    for (uint32 kind = 0; kind < 5; ++kind) {
        const auto make = [&](Allocator& allocator) noexcept {
            switch (kind) {
            case 0:
                return ChainGoalStep::Make(chains, allocator).Error();
            case 1:
                return BlendToSourceGoalStep::Make(blend, allocator).Error();
            case 2:
                return OffsetGoalStep::Make(offset, allocator).Error();
            case 3:
                return ScaleGoalStep::Make(scale, allocator).Error();
            default:
                return WeaponGoalStep({}, allocator).CloneUnbound(allocator).Error();
            }
        };
        test::NFailAllocator failing(scene.allocator);
        CHECK(make(failing) == ErrorCode::None);
        const uint64 attempts = failing.Attempts();
        CHECK(attempts == (kind == 4 ? 1u : 2u));
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            test::NFailAllocator limited(scene.allocator);
            limited.FailOnAttempt(attempt);
            CHECK(make(limited) == ErrorCode::OutOfMemory);
        }
    }
}

TEST(RetargetIk_RunsWithoutAllocating) {
    IkScene scene(29);
    scene.AddLimbGoals();
    ChainGoalStepSettings chains(scene.allocator);
    scene.AddGoalStep(ChainGoalStep::Make(chains, scene.allocator));
    REQUIRE(scene.BindWithIk());
    test::NFailAllocator counted(scene.allocator);
    RetargetRunner runner(counted);
    REQUIRE(runner.Bind(scene.binding));
    const uint64 attempts = counted.Attempts();
    const Array<Transform3f> component = scene.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    for (uint32 frame = 0; frame < 5; ++frame) {
        (void)runner.Run(input, scene.local.View());
    }

    CHECK(counted.Attempts() == attempts);
}

} // namespace rocks::retarget_ik_tests_file
