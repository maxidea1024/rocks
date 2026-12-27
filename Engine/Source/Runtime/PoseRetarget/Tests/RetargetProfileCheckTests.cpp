#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <Platform/PlatformMath.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/Test.h>

// 리타깃 에셋의 프로필의 검사의 시험이다(Docs/Design/PoseRetarget 5.2·5.6절).
namespace rocks {

namespace retarget_profile_check_tests_file {

using namespace retarget_test;
using pose_retarget_fixture::TestLiftGoalStepDefinition;
using pose_retarget_fixture::TestLiftStepDefinition;
using All = AllRetargetSteps;
using Kind = PoseRetargetIssue::Kind;

constexpr uint32 None = PoseRetargetIssue::None;

// 잘못 하나와 그 자리다.
struct ProfileIssue {
    Kind kind;
    StringView path;
    uint32 profile = None;
    uint32 step = None;
    uint32 goalStep = None;
    StringView message = {};
};

bool Finds(RetargetAssetScene& scene, std::initializer_list<ProfileIssue> expected) noexcept {
    const Array<PoseRetargetIssue> found = scene.Issues();
    usize index = 0;
    for (const ProfileIssue& wanted : expected) {
        if (index >= found.Size()) {
            return false;
        }

        const PoseRetargetIssue& issue = found[index++];
        if (issue.kind != wanted.kind || issue.path.View() != wanted.path ||
            issue.profile != wanted.profile || issue.step != wanted.step ||
            issue.goalStep != wanted.goalStep || issue.message.View() != wanted.message) {
            return false;
        }
    }

    return index == found.Size();
}

} // namespace retarget_profile_check_tests_file

using namespace retarget_profile_check_tests_file;

TEST(RetargetProfileCheck_FindsWrongNames) {
    RetargetProfileScene scene;
    (void)scene.AddProfile("");
    (void)scene.AddProfile("A", "B");
    (void)scene.AddProfile("B", "C");
    (void)scene.AddProfile("C", "A");
    (void)scene.AddProfile("a");
    (void)scene.AddProfile("Self", "Self");
    (void)scene.AddProfile("Lost", "Missing");
    // 다른 것끼리 도는 고리로 들어가는 것은 이 프로필의 잘못이 아니다.
    (void)scene.AddProfile("Into", "A");
    (void)scene.AddProfile("");
    (void)scene.AddProfile("Fine", "Lost");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::EmptyProfileName, "profiles[0].name"},
                         {Kind::RecursiveProfile, "profiles[1].parent"},
                         {Kind::RecursiveProfile, "profiles[2].parent"},
                         {Kind::RecursiveProfile, "profiles[3].parent"},
                         {Kind::RepeatedProfileName, "profiles[4].name"},
                         {Kind::RecursiveProfile, "profiles[5].parent"},
                         {Kind::UnknownProfile, "profiles[6].parent"},
                         {Kind::EmptyProfileName, "profiles[8].name"}})));
    CHECK(scene.ready);
}

// 모든 프로필이 한 고리에 있으면 고리의 길이가 프로필의 수와 같다.
TEST(RetargetProfileCheck_FindsALoopOfAllProfiles) {
    RetargetProfileScene scene;
    (void)scene.AddProfile("A", "B");
    (void)scene.AddProfile("B", "C");
    (void)scene.AddProfile("C", "A");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::RecursiveProfile, "profiles[0].parent"},
                         {Kind::RecursiveProfile, "profiles[1].parent"},
                         {Kind::RecursiveProfile, "profiles[2].parent"}})));
    CHECK(scene.ready);
}

TEST(RetargetProfileCheck_FindsWrongPoses) {
    RetargetProfileScene scene;
    scene.AddPose(RetargetSide::Source, "Bent", "head", 0.0f);
    scene.AddPose(RetargetSide::Target, "Lifted", "head", 0.0f);
    RetargetProfile& first = scene.Profile(scene.AddProfile("First"));
    REQUIRE(scene.ready);
    first.changesSourcePose = first.changesTargetPose = true;
    CHECK(Finds(scene, {}));
    first.sourcePose = scene.Intern("bent");
    first.targetPose = scene.Intern("lifted");
    CHECK(Finds(scene, {}));
    first.sourcePose = scene.Intern("Lifted");
    first.targetPose = scene.Intern("Bent");
    CHECK((Finds(scene, {{Kind::UnknownPose, "profiles[0].sourcePose"},
                         {Kind::UnknownPose, "profiles[0].targetPose"}})));
    first.changesSourcePose = false;
    CHECK((Finds(scene, {{Kind::UnknownPose, "profiles[0].targetPose"}})));
    first.changesTargetPose = false;
    CHECK(Finds(scene, {}));
    CHECK(scene.ready);
}

// 값 하나마다 어느 칸이 틀렸는지 알린다.
TEST(RetargetProfileCheck_FindsWrongOverrides) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    (void)scene.AddProfile("Fine");
    const uint32 profile = scene.AddProfile("Wrong");
    scene.Override(profile, "Pelvis", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    CHECK(Finds(scene, {}));
    constexpr Kind Fine = Kind::MissingRig;
    const struct {
        StringView step;
        StringView chain;
        StringView field;
        StringView value;
        Kind kind;
        // 프로필의 값의 칸이다.
        StringView place = {};
    } cases[] = {
        {"Missing", "", "isEnabled", "true", Kind::UnknownStep, "step"},
        {"", "", "isEnabled", "true", Kind::UnknownStep, "step"},
        {"Chains", "tail", "isEnabled", "true", Kind::UnknownChainRow, "chain"},
        // 사슬의 목록이 없는 step이다.
        {"Root", "arm_l", "isEnabled", "true", Kind::UnknownChainRow, "chain"},
        {"Pelvis", "", "missing", "1", Kind::UnknownField, "field"},
        {"Pelvis", "", "", "1", Kind::UnknownField, "field"},
        {"Pelvis", "", "settings.", "1", Kind::UnknownField, "field"},
        {"Chains", "arm_l", "settings.alpha", "1", Kind::UnknownField, "field"},
        {"Chains", "", "settings.chains[5].isEnabled", "true", Kind::UnknownField, "field"},
        {"Chains", "", "settings.chains[4].isEnabled", "true", Fine},
        // 목록, 구조체, 벡터, 참조는 통째로 바꾸지 못한다.
        {"Chains", "", "settings.chains", "[]", Kind::LockedField, "field"},
        {"Chains", "", "settings.chains[0]", "{}", Kind::LockedField, "field"},
        {"Pelvis", "", "settings", "{}", Kind::LockedField, "field"},
        {"Pelvis", "", "settings.localOffset", "{}", Kind::LockedField, "field"},
        {"IK", "", "rig", "null", Kind::LockedField, "field"},
        {"IK", "", "goalSteps", "[]", Kind::LockedField, "field"},
        // step과 줄을 찾는 열쇠다.
        {"Pelvis", "", "name", "Other", Kind::LockedField, "field"},
        {"Chains", "arm_l", "chain", "arm_r", Kind::LockedField, "field"},
        {"Chains", "", "settings.chains[1].chain", "arm_r", Kind::LockedField, "field"},
        {"Floor", "", "settings.toes[1].chain", "leg_l", Kind::LockedField, "field"},
        {"Floor", "", "settings.toes[1].bone", "toe_l", Fine},
        {"Stride", "", "settings.directionChain", "leg_l", Fine},
        {"Pelvis", "", "settings.localOffset.x", "high", Kind::InvalidValue, "value"},
        {"Pelvis", "", "settings.localOffset.x", "", Kind::InvalidValue, "value"},
        {"Pelvis", "", "lodLimit", "1.5", Kind::InvalidValue, "value"},
        {"Pelvis", "", "lodLimit", "4294967296", Kind::InvalidValue, "value"},
        {"Pelvis", "", "isEnabled", "maybe", Kind::InvalidValue, "value"},
        {"Pelvis", "", "settings.localRotationOffset.w", "0.5", Fine},
        {"Chains", "arm_l", "rotationMode", "Sideways", Kind::InvalidValue, "value"},
        {"Chains", "arm_l", "rotationMode", "CopyLocal", Fine},
    };
    Array<RetargetOverride>& overrides = scene.Profile(profile).overrides;
    for (const auto& one : cases) {
        REQUIRE(overrides.TryRemoveAt(1, overrides.Size() - 1));
        scene.Override(profile, one.step, one.chain, one.field, one.value);
        REQUIRE(scene.ready);
        StringBuilder<64> path(scene.env.allocator);
        path.AppendFormat("profiles[1].overrides[1].{}", one.place);
        CHECK(one.kind == Fine ? Finds(scene, {}) : Finds(scene, {{one.kind, path.View()}}));
    }

    CHECK(scene.ready);
}

// 열쇠와 이름이 같아도 다른 자리의 칸은 바꿀 수 있고, 읽기 전용 칸은 바꿀 수 없다.
TEST(RetargetProfileCheck_LocksOnlyTheKeys) {
    RetargetProfileScene scene;
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    lift->name = scene.Intern("Lift");
    lift->bone = scene.Intern("head");
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "Lift", "", "settings.name", "Other");
    scene.Override(profile, "Lift", "", "settings.range.chain", "spine");
    REQUIRE(scene.ready);
    CHECK(Finds(scene, {}));
    scene.Override(profile, "Lift", "", "settings.fixed", "1");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::LockedField, "profiles[0].overrides[2].field"}})));
    CHECK(scene.ready);
}

// 이름이 없는 step이 있어도 이름을 적지 않은 값은 아무 step도 부르지 않는다.
TEST(RetargetProfileCheck_FindsNoStepWithoutAName) {
    RetargetProfileScene scene;
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    (void)scene.AddGoalStep<TestLiftGoalStepDefinition>(0);
    REQUIRE(scene.ready);
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::UnknownStep, "profiles[0].overrides[0].step"}})));

    // 사본을 만들 수 없는 step이어도 사본을 만들려 하지 않는다.
    REQUIRE(scene.registry.Discard(scene.access, ik->goalSteps.View()[0]));
    CHECK((Finds(scene, {{Kind::UnreadableStep, "", None, 0, 0},
                         {Kind::UnknownStep, "profiles[0].overrides[0].step"}})));
    CHECK(scene.ready);
}

// 같은 칸의 다른 잘못과, 다른 칸의 같은 잘못은 새 잘못이다.
TEST(RetargetProfileCheck_TellsProblemsApart) {
    RetargetProfileScene scene;
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    lift->name = scene.Intern("Lift");
    lift->bone = scene.Intern("head");
    lift->height = platform::PlatformMath::QuietNaN<float>();
    (void)scene.AddStep<IkRetargetStepDefinition>();
    auto* const stride = scene.AddGoalStep<StrideWarpGoalStepDefinition>(1);
    REQUIRE(scene.ready);
    stride->name = scene.Intern("Stride");
    stride->settings.directionSource = StrideDirectionSource::Chain;
    const uint32 kind = scene.AddProfile("Kind");
    const uint32 place = scene.AddProfile("Place");
    scene.Override(kind, "Stride", "", "settings.directionChain", "tail");
    scene.Override(place, "Lift", "", "settings.offset.x", "nan");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::InvalidSetting, "height", None, 0},
                         {Kind::MissingChain, "settings.directionChain", None, 1, 0},
                         {Kind::UnknownChain, "settings.directionChain", kind, 1, 0},
                         {Kind::InvalidSetting, "settings.offset", place, 0}})));
    CHECK(scene.ready);
}

// 커브와 게임 값에 이은 줄에서 어느 칸이 틀렸는지 알린다.
TEST(RetargetProfileCheck_FindsWrongDrivers) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    (void)scene.AddGameValue("number", RetargetGameValueKind::Number);
    (void)scene.AddGameValue("flag", RetargetGameValueKind::Bool);
    (void)scene.AddGameValue("vector", RetargetGameValueKind::Vector);
    (void)scene.AddGameValue("rotation", RetargetGameValueKind::Rotation);
    const uint32 profile = scene.AddProfile("Driven");
    REQUIRE(scene.ready);
    constexpr Kind Fine = Kind::MissingRig;
    const struct {
        StringView step;
        StringView chain;
        StringView field;
        StringView curve;
        StringView gameValue;
        StringView value;
        Kind kind;
        StringView place = {};
    } cases[] = {
        {"Pelvis", "", "settings.rotationAlpha", "c", "number", "1", Fine},
        {"Pelvis", "", "settings.rotationAlpha", "c", "", "", Fine},
        {"Pelvis", "", "settings.localOffset", "", "vector", "", Fine},
        {"Pelvis", "", "settings.localOffset.y", "c", "number", "2", Fine},
        {"Pelvis", "", "settings.localRotationOffset", "", "rotation", "", Fine},
        {"Pelvis", "", "settings.usesGroundFalloff", "c", "flag", "", Fine},
        {"Pelvis", "", "isEnabled", "c", "flag", "false", Fine},
        {"Chains", "arm_l", "isEnabled", "c", "flag", "", Fine},
        {"Chains", "", "settings.chains[0].rotationAlpha", "c", "number", "", Fine},
        {"Goal", "arm_l", "offset", "", "vector", "", Fine},
        // 매 프레임 바꿀 수 없는 칸이다.
        {"Pelvis", "", "settings.scaleHorizontal", "c", "", "", Kind::UndrivableField, "field"},
        {"Pelvis", "", "lodLimit", "c", "", "", Kind::UndrivableField, "field"},
        {"Pelvis", "", "name", "c", "", "", Kind::UndrivableField, "field"},
        {"Pelvis", "", "settings", "", "vector", "", Kind::UndrivableField, "field"},
        {"Pelvis", "", "settings.sourceBone", "c", "", "", Kind::UndrivableField, "field"},
        // 회전의 성분 하나를 바꾸면 회전이 아니게 된다.
        {"Pelvis", "", "settings.localRotationOffset.x", "c", "", "", Kind::UndrivableField,
         "field"},
        {"Chains", "arm_l", "rotationMode", "c", "", "", Kind::UndrivableField, "field"},
        {"Chains", "arm_l", "chain", "c", "", "", Kind::UndrivableField, "field"},
        {"Chains", "", "settings.chains", "c", "", "", Kind::UndrivableField, "field"},
        {"Chains", "", "settings.chains[0]", "c", "", "", Kind::UndrivableField, "field"},
        {"Floor", "leg_r", "foot.toe", "c", "", "", Kind::UndrivableField, "field"},
        {"Floor", "", "settings.toes[0].length", "c", "", "", Kind::UndrivableField, "field"},
        {"Copy", "", "settings.excludedBones[0]", "c", "", "", Kind::UndrivableField, "field"},
        {"Pelvis", "", "settings.missing", "c", "", "", Kind::UnknownField, "field"},
        {"Chains", "", "settings.chains[5].rotationAlpha", "c", "", "", Kind::UnknownField,
         "field"},
        {"Chains", "tail", "rotationAlpha", "c", "", "", Kind::UnknownChainRow, "chain"},
        // 커브는 수 하나다.
        {"Pelvis", "", "settings.localOffset", "c", "vector", "", Kind::MismatchedCurve, "curve"},
        {"Pelvis", "", "settings.localRotationOffset", "c", "", "", Kind::MismatchedCurve, "curve"},
        {"Pelvis", "", "settings.rotationAlpha", "c", "unknown", "", Kind::UnknownGameValue,
         "gameValue"},
        {"Pelvis", "", "settings.rotationAlpha", "", "flag", "", Kind::MismatchedGameValue,
         "gameValue"},
        {"Pelvis", "", "settings.usesGroundFalloff", "", "number", "", Kind::MismatchedGameValue,
         "gameValue"},
        {"Pelvis", "", "settings.localOffset", "", "number", "", Kind::MismatchedGameValue,
         "gameValue"},
        {"Pelvis", "", "settings.localOffset.x", "", "vector", "", Kind::MismatchedGameValue,
         "gameValue"},
        {"Pelvis", "", "settings.localRotationOffset", "", "vector", "", Kind::MismatchedGameValue,
         "gameValue"},
        {"Pelvis", "", "isEnabled", "", "number", "", Kind::MismatchedGameValue, "gameValue"},
        // 이은 칸의 value도 맞아야 한다.
        {"Pelvis", "", "settings.rotationAlpha", "c", "", "high", Kind::InvalidValue, "value"},
        {"Pelvis", "", "settings.localOffset", "", "vector", "{}", Kind::LockedField, "field"},
    };
    for (const auto& one : cases) {
        scene.Profile(profile).overrides.Clear();
        scene.Drive(profile, one.step, one.chain, one.field, one.curve, one.gameValue, one.value);
        REQUIRE(scene.ready);
        StringBuilder<64> path(scene.env.allocator);
        path.AppendFormat("profiles[0].overrides[0].{}", one.place);
        CHECK(one.kind == Fine ? Finds(scene, {}) : Finds(scene, {{one.kind, path.View()}}));
    }

    CHECK(scene.ready);
}

TEST(RetargetProfileCheck_FindsWrongGameValues) {
    RetargetProfileScene scene;
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    lift->name = scene.Intern("Lift");
    lift->bone = scene.Intern("head");
    (void)scene.AddGameValue("a", RetargetGameValueKind::Number);
    (void)scene.AddGameValue("", RetargetGameValueKind::Number);
    (void)scene.AddGameValue("A", RetargetGameValueKind::Vector);
    (void)scene.AddGameValue("", RetargetGameValueKind::Number);
    // 겹친 이름은 앞의 것의 종류다.
    scene.Drive(scene.AddProfile("Driven"), "Lift", "", "height", "", "a");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::EmptyGameValueName, "gameValues[1].name"},
                         {Kind::RepeatedGameValueName, "gameValues[2].name"},
                         {Kind::EmptyGameValueName, "gameValues[3].name"}})));
    CHECK(scene.ready);
}

// 켜는 값을 이은 step은 꺼 두었어도 언제 돌지 모르므로 본다.
TEST(RetargetProfileCheck_LooksIntoStepsThatMayTurnOn) {
    RetargetProfileScene scene;
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    auto* const goal = scene.AddGoalStep<TestLiftGoalStepDefinition>(0);
    REQUIRE(scene.ready);
    ik->name = scene.Intern("IK");
    goal->name = scene.Intern("Goal");
    ik->isEnabled = goal->isEnabled = false;
    goal->height = platform::PlatformMath::QuietNaN<float>();
    const uint32 onlyGoal = scene.AddProfile("GoalStep");
    const uint32 both = scene.AddProfile("Both", "GoalStep");
    scene.Drive(onlyGoal, "Goal", "", "isEnabled", "on", "");
    REQUIRE(scene.ready);
    CHECK(Finds(scene, {}));
    scene.Drive(both, "IK", "", "isEnabled", "on", "");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::InvalidSetting, "height", both, 0, 0}})));

    // 뒤에서 이음을 지우고 끄면 돌지 않는다.
    scene.Override(both, "IK", "", "isEnabled", "false");
    REQUIRE(scene.ready);
    CHECK(Finds(scene, {}));
    CHECK(scene.ready);
}

// 프로필을 켜서 step에 새로 생기는 잘못만 알린다.
TEST(RetargetProfileCheck_FindsNewProblemsOfTheSteps) {
    RetargetProfileScene scene;
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    lift->name = scene.Intern("Lift");
    lift->height = platform::PlatformMath::QuietNaN<float>();
    REQUIRE(lift->settings.note.TryAssign("old").IsOk());
    const uint32 parent = scene.AddProfile("Parent");
    const uint32 child = scene.AddProfile("Child", "Parent");
    const uint32 grandchild = scene.AddProfile("Grandchild", "Child");
    scene.Override(parent, "Lift", "", "settings.sourceChain", "tail");
    scene.Override(child, "Lift", "", "settings.note", "new");
    // parent의 잘못을 고친다.
    scene.Override(grandchild, "Lift", "", "settings.sourceChain", "spine");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::MissingBone, "bone", None, 0},
                         {Kind::InvalidSetting, "height", None, 0},
                         {Kind::StepProblem, "settings.note", None, 0, None, "old"},
                         {Kind::UnknownChain, "settings.sourceChain", parent, 0},
                         {Kind::StepProblem, "settings.note", child, 0, None, "new"}})));

    // 구조체의 검증 hook이 거절한 값도 그 값만 알린다. 앞의 값은 그대로 듣는다.
    scene.Override(grandchild, "Lift", "", "settings.range.maximum", "-1");
    scene.Override(grandchild, "Lift", "", "settings.range.maximum", "0.5");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::MissingBone, "bone", None, 0},
                         {Kind::InvalidSetting, "height", None, 0},
                         {Kind::StepProblem, "settings.note", None, 0, None, "old"},
                         {Kind::UnknownChain, "settings.sourceChain", parent, 0},
                         {Kind::StepProblem, "settings.note", child, 0, None, "new"},
                         {Kind::InvalidValue, "profiles[2].overrides[1].value"}})));
    REQUIRE(scene.Profile(grandchild).overrides.TryRemoveAt(1, 2));

    // 꺼진 step은 보지 않는다. 켜면 모두 새 잘못이다.
    lift->isEnabled = false;
    CHECK(Finds(scene, {}));
    scene.Override(child, "Lift", "", "isEnabled", "true");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::MissingBone, "bone", child, 0},
                         {Kind::InvalidSetting, "height", child, 0},
                         {Kind::UnknownChain, "settings.sourceChain", child, 0},
                         {Kind::StepProblem, "settings.note", child, 0, None, "new"}})));
    CHECK(scene.ready);
}

// 담은 step을 켜면 그 목표 step도 본다.
TEST(RetargetProfileCheck_LooksIntoTheGoalSteps) {
    RetargetProfileScene scene;
    (void)scene.AddStep<PelvisRetargetStepDefinition>();
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    scene.AddGoalStepHandle(1, ObjectHandle{});
    auto* const goal = scene.AddGoalStep<TestLiftGoalStepDefinition>(1);
    REQUIRE(scene.ready);
    ik->name = scene.Intern("IK");
    ik->isEnabled = false;
    goal->name = scene.Intern("Goal");
    goal->isEnabled = false;
    goal->height = platform::PlatformMath::QuietNaN<float>();
    const uint32 onlyStep = scene.AddProfile("Step");
    const uint32 onlyGoal = scene.AddProfile("GoalStep");
    scene.Override(onlyStep, "IK", "", "isEnabled", "true");
    scene.Override(onlyGoal, "Goal", "", "isEnabled", "true");
    REQUIRE(scene.ready);
    CHECK(Finds(scene, {}));

    // 목표 step만 켜서는 돌지 않는다. 둘 다 켜야 돈다.
    scene.Profile(onlyGoal).parent = scene.Intern("Step");
    CHECK((Finds(scene, {{Kind::InvalidSetting, "height", onlyGoal, 1, 1}})));
    scene.Profile(onlyGoal).parent = Name{};
    goal->isEnabled = true;
    CHECK((Finds(scene, {{Kind::InvalidSetting, "height", onlyStep, 1, 1}})));

    // 끄는 프로필은 잘못을 만들지 않는다.
    ik->isEnabled = true;
    REQUIRE(scene.Profile(onlyStep).overrides[0].value.TryAssign("false").IsOk());
    CHECK((Finds(
        scene, {{Kind::EmptyStep, "", None, 1, 0}, {Kind::InvalidSetting, "height", None, 1, 1}})));
    CHECK(scene.ready);
}

TEST(RetargetProfileCheck_FindsStepsThatCannotBeCopied) {
    RetargetProfileScene scene;
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    (void)scene.AddGoalStep<TestLiftGoalStepDefinition>(0);
    REQUIRE(scene.ready);
    ik->name = scene.Intern("IK");
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "IK", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    REQUIRE(scene.registry.Discard(scene.access, ik->goalSteps.View()[0]));
    CHECK((Finds(scene,
                 {{Kind::UnreadableStep, "", None, 0, 0}, {Kind::UncopiedStep, "", profile, 0}})));

    // 꺼진 step 안의 읽지 못하는 목표 step은 에셋의 잘못이 아니다.
    ik->isEnabled = false;
    CHECK((Finds(scene, {{Kind::UncopiedStep, "", profile, 0}})));
    CHECK(scene.ready);
}

// 사본을 만들지 못한 step은 프로필을 켜도 에셋의 값이다. 목표 step도 그렇게 본다.
TEST(RetargetProfileCheck_TreatsUncopiedStepsAsUnchanged) {
    RetargetProfileScene scene;
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    (void)scene.AddGoalStep<TestLiftGoalStepDefinition>(0);
    auto* const goal = scene.AddGoalStep<TestLiftGoalStepDefinition>(0);
    REQUIRE(scene.ready);
    ik->name = scene.Intern("IK");
    ik->isEnabled = false;
    goal->name = scene.Intern("Goal");
    const uint32 parent = scene.AddProfile("Parent");
    const uint32 child = scene.AddProfile("Child", "Parent");
    scene.Override(parent, "IK", "", "isEnabled", "true");
    scene.Override(child, "Goal", "", "height", "nan");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::InvalidSetting, "height", child, 0, 1}})));

    // 이제 IK step은 켜지지 않으므로 그 안의 목표 step도 돌지 않는다. parent의 잘못은 한 번만
    // 적는다.
    REQUIRE(scene.registry.Discard(scene.access, ik->goalSteps.View()[0]));
    CHECK((Finds(scene, {{Kind::UncopiedStep, "", parent, 0}})));
    CHECK(scene.ready);
}

// 이름이 같은 step이 여럿이면 값 하나의 같은 잘못은 한 번만 적는다.
TEST(RetargetProfileCheck_ReportsAnOverrideOnce) {
    RetargetProfileScene scene;
    auto* const pelvis = scene.AddStep<PelvisRetargetStepDefinition>();
    auto* const chains = scene.AddStep<ChainRetargetStepDefinition>();
    REQUIRE(scene.ready);
    pelvis->name = chains->name = scene.Intern("Same");
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "Same", "", "missing", "1");
    scene.Override(profile, "Same", "", "lodLimit", "high");
    REQUIRE(scene.ready);
    CHECK((Finds(scene, {{Kind::RepeatedStepName, "name", None, 1},
                         {Kind::UnknownField, "profiles[0].overrides[0].field"},
                         {Kind::InvalidValue, "profiles[0].overrides[1].value"}})));
    CHECK(scene.ready);
}

TEST(RetargetProfileCheck_WritesTheProfileOfTheProblem) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetargetIssue issue(scene.env.allocator);
    issue.kind = Kind::MissingBone;
    issue.step = 3;
    issue.goalStep = 1;
    issue.profile = 2;
    REQUIRE(issue.path.TryAssign("settings.bone").IsOk());
    StringBuilder<128> text(scene.env.allocator);
    AppendPoseRetargetIssue(issue, text);
    CHECK(text.View() == "no bone is set (steps[3].goalSteps[1].settings.bone with profiles[2])");
}

} // namespace rocks
