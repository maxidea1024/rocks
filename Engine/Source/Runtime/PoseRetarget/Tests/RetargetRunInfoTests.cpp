#include "../../IkRig/Tests/IkTestRig.h"
#include "RetargetGoalProbe.h"
#include "RetargetIkScene.h"

#include <Base/InitializerList.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 러너가 마지막 Run에서 한 일을 알리는 자리다(Docs/Design/PoseRetarget 5.3절).
namespace rocks::retarget_run_info_tests_file {

namespace {

using namespace rocks::retarget_test;

using Info = RetargetRunInfo;
using Reason = RetargetRunInfo::RestReason;

// IkScene의 step은 골반, 사슬, 보는 step, IK다.
constexpr uint32 IkStep = 3;

struct InfoScene : IkScene {
    explicit InfoScene(uint64 seed) noexcept : IkScene(seed), info(allocator) {
        AddLimbGoals();
    }

    RetargetResult RunAt(uint32 lod, bool isIkEnabled = true) noexcept {
        const Array<Transform3f> component = source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = 0.1;
        input.lod = lod;
        input.isIkEnabled = isIkEnabled;
        return Run(input);
    }

    const Info& Look() noexcept {
        CHECK(runner.Describe(info));
        return info;
    }

    const Info::Goal* Goal(StringView name) noexcept {
        const Name wanted = Intern(name);
        for (const Info::Goal& goal : info.goals) {
            if (goal.name == wanted) {
                return &goal;
            }
        }

        return nullptr;
    }

    // 쉰 step이 wanted와 같은 차례로 모두 있는지다.
    bool Rests(std::initializer_list<Info::RestingStep> wanted) noexcept {
        if (info.resting.Size() != wanted.size()) {
            return false;
        }

        usize index = 0;
        for (const Info::RestingStep& one : wanted) {
            const Info::RestingStep& found = info.resting[index++];
            if (found.step != one.step || found.goalStep != one.goalStep ||
                found.reason != one.reason) {
                return false;
            }
        }

        return true;
    }

    Info info;
};

constexpr Info::RestingStep Resting(uint32 step, Reason reason,
                                    uint32 goalStep = Info::NoGoalStep) noexcept {
    return {.step = step, .goalStep = goalStep, .reason = reason};
}

} // namespace

TEST(RetargetRunInfo_ShowsTheGoalsOfTheLastRun) {
    InfoScene scene(701);
    // 사슬이 움직이지 않는 목표다.
    IkRigGoal loose;
    loose.name = scene.Intern("loose");
    loose.bone = scene.Intern("head");
    REQUIRE(scene.goals.TryPushBack(loose));
    REQUIRE(scene.BindWithIk());
    CHECK(!scene.Look().hasRun && scene.info.goals.IsEmpty() && scene.info.resting.IsEmpty());
    for (uint32 frame = 0; frame < 3; ++frame) {
        scene.PoseSource();
        (void)scene.RunAt(0);
        const Info& info = scene.Look();
        CHECK(info.hasRun && info.resting.IsEmpty());
        CHECK(info.result.rejectedStep == RetargetResult::None);
        REQUIRE(info.goals.Size() == 5);
        for (const Limb& limb : Limbs) {
            StringBuilder<32> name(scene.allocator);
            name.AppendFormat("goal_{}", limb.chain);
            const Info::Goal* const goal = scene.Goal(name.View());
            REQUIRE(goal != nullptr);
            CHECK(goal->chain == scene.Intern(limb.chain));
            CHECK(goal->bone == scene.target.Find(limb.end) && goal->step == IkStep);
            CHECK(goal->isEnabled && !goal->isPlanted);
            // 솔버가 본을 목표에 둔다.
            CHECK(ik_test::NearPoint(goal->position, scene.result[goal->bone].translation, 1e-3));
            CHECK(AngularDistance(goal->rotation, scene.result[goal->bone].rotation) < 1e-3);
        }

        const Info::Goal* const free = scene.Goal("loose");
        REQUIRE(free != nullptr);
        CHECK(free->chain == Name{} && free->isEnabled);
        CHECK(ik_test::NearPoint(free->position,
                                 scene.before[scene.target.Find("head")].translation, 1e-3));
    }
}

TEST(RetargetRunInfo_ShowsBothPoses) {
    InfoScene scene(702);
    REQUIRE(scene.BindWithIk());
    scene.PoseSource();
    (void)scene.RunAt(0);
    const Array<Transform3d> source = scene.SourceNow();
    REQUIRE(scene.runner.SourcePose().Size() == source.Size());
    for (usize bone = 0; bone < source.Size(); ++bone) {
        CHECK(ik_test::NearPoint(scene.runner.SourcePose()[bone].translation,
                                 source[bone].translation, 1e-3));
    }

    const IkPose& target = scene.runner.TargetPose();
    for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
        REQUIRE(target.IsEvaluated(bone));
        CHECK(ik_test::NearPoint(target.Component(bone).translation, scene.result[bone].translation,
                                 1e-3));
    }
}

// step과 목표 step이 쉰 까닭이다. IK를 끄면 목표가 없다.
TEST(RetargetRunInfo_SaysWhyStepsRest) {
    InfoScene scene(703);
    ProbeLog near;
    GoalProbeLog always;
    GoalProbeLog low;
    scene.AddStep(ProbeStep::Make(near, scene.allocator), 1);
    scene.AddGoalStep(GoalProbe::Make(always, scene.allocator));
    scene.AddGoalStep(GoalProbe::Make(low, scene.allocator), 0);
    REQUIRE(scene.BindWithIk());
    constexpr uint32 Near = 2;
    constexpr uint32 Ik = 4;
    (void)scene.RunAt(0);
    CHECK(scene.Look().resting.IsEmpty() && scene.info.goals.Size() == 4);
    (void)scene.RunAt(1);
    CHECK(scene.Look().goals.Size() == 4);
    CHECK(scene.Rests({Resting(Ik, Reason::PastLod, 1)}));
    (void)scene.RunAt(2);
    (void)scene.Look();
    CHECK(scene.Rests({Resting(Near, Reason::PastLod), Resting(Ik, Reason::PastLod, 1)}));
    (void)scene.RunAt(0, false);
    CHECK(scene.Look().goals.IsEmpty());
    CHECK(scene.Rests({Resting(Ik, Reason::IkOff)}));
    (void)scene.RunAt(1, false);
    (void)scene.Look();
    CHECK(scene.Rests({Resting(Ik, Reason::IkOff), Resting(Ik, Reason::PastLod, 1)}));
    // 앞의 것이 남지 않는다.
    (void)scene.RunAt(0);
    CHECK(scene.Look().resting.IsEmpty() && scene.info.goals.Size() == 4);
}

// 어떤 step이 실패해도 나머지는 그대로 알린다.
TEST(RetargetRunInfo_KeepsTheResult) {
    InfoScene scene(704);
    ProbeLog broken;
    broken.succeeds = false;
    scene.AddStep(ProbeStep::Make(broken, scene.allocator));
    REQUIRE(scene.BindWithIk());
    CHECK(scene.RunAt(0).rejectedStep == 2);
    CHECK(scene.Look().result.rejectedStep == 2);
    CHECK(scene.info.resting.IsEmpty() && scene.info.goals.Size() == 4);
}

// 러너를 옮기면 기록도 따라간다. 다시 연결하면 돌 때까지 비어 있다.
TEST(RetargetRunInfo_BelongsToTheBinding) {
    InfoScene scene(705);
    InfoScene other(706);
    REQUIRE((scene.BindWithIk() && other.BindWithIk()));
    (void)scene.RunAt(0);
    REQUIRE(scene.Look().goals.Size() == 4);
    const Vec3d place = scene.info.goals[0].position;
    RetargetRunner moved(Move(scene.runner));
    CHECK(moved.Describe(scene.info));
    REQUIRE(scene.info.goals.Size() == 4);
    CHECK(scene.info.hasRun && scene.info.goals[0].position == place);
    // 같은 연결이면 그대로다.
    CHECK(moved.Bind(scene.binding));
    CHECK(moved.Describe(scene.info));
    CHECK(scene.info.hasRun);
    CHECK(moved.Bind(other.binding));
    CHECK(moved.Describe(scene.info));
    CHECK(!scene.info.hasRun && scene.info.goals.IsEmpty() && scene.info.resting.IsEmpty());
}

TEST(RetargetRunInfo_AllocationFailures) {
    InfoScene scene(707);
    GoalProbeLog low;
    scene.AddGoalStep(GoalProbe::Make(low, scene.allocator), 0);
    REQUIRE(scene.BindWithIk());
    for (const bool isIkEnabled : {true, false}) {
        (void)scene.RunAt(1, isIkEnabled);
        uint64 failures = 0;
        bool passed = false;
        for (uint64 attempt = 1; attempt < 20 && !passed; ++attempt) {
            test::NFailAllocator failing(scene.allocator);
            Info info(failing);
            failing.FailOnAttempt(attempt);
            const auto described = scene.runner.Describe(info);
            failing.DisableFailure();
            passed = described.IsOk();
            failures += passed ? 0 : 1;
            CHECK((passed || described.Error() == ErrorCode::OutOfMemory));
            // 같은 배열로 다시 부르면 된다.
            CHECK(scene.runner.Describe(info));
            CHECK(info.resting.Size() == (isIkEnabled ? 1u : 2u));
            CHECK(info.goals.Size() == (isIkEnabled ? 4u : 0u));
        }

        CHECK((passed && failures > 0));
    }
}

} // namespace rocks::retarget_run_info_tests_file
