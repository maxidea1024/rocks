#include "RetargetAllSteps.h"

#include <Base/InitializerList.h>
#include <IkRig/IkRig.generated.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetValidateContext.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리타깃 에셋의 검사의 시험이다(Docs/Design/PoseRetarget 5.1·5.6절).
namespace rocks {

namespace pose_retarget_check_tests_file {

using namespace retarget_test;
using pose_retarget_fixture::TestLiftGoalStepDefinition;
using pose_retarget_fixture::TestLiftStepDefinition;
using All = AllRetargetSteps;
using Kind = PoseRetargetIssue::Kind;

constexpr uint32 None = PoseRetargetIssue::None;

// 잘못 하나와 그 자리다.
struct Expected {
    Kind kind;
    uint32 step = None;
    uint32 goalStep = None;
    StringView path = {};
};

bool HasExactly(const Array<PoseRetargetIssue>& found, Span<const Expected> expected) noexcept {
    if (found.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < found.Size(); ++index) {
        const PoseRetargetIssue& issue = found[index];
        const Expected& wanted = expected[index];
        if (issue.kind != wanted.kind || issue.step != wanted.step ||
            issue.goalStep != wanted.goalStep || issue.path.View() != wanted.path) {
            return false;
        }
    }

    return true;
}

// 이름을 바꿨다가 되돌린다.
class NameChange {
public:
    NameChange(Name& field, Name value) noexcept : field_(field), before_(field) {
        field_ = value;
    }

    NameChange(const NameChange&) = delete;
    NameChange& operator=(const NameChange&) = delete;

    ~NameChange() {
        field_ = before_;
    }

private:
    Name& field_;
    Name before_;
};

} // namespace pose_retarget_check_tests_file

using namespace pose_retarget_check_tests_file;

TEST(PoseRetargetCheck_AcceptsEveryStep) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    CHECK(scene.Issues().IsEmpty());
    CHECK(scene.ready);
}

// 정의마다 모든 칸의 값을 본다. 칸의 종류(수, 벡터, 회전, 안에 든 구조체, 목록의 항목)와 깊이가
// 다른 것을 고른다.
TEST(PoseRetargetCheck_FindsWrongValues) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.AddPose(RetargetSide::Source, "bent", "head", 0.0f);
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    const struct {
        float* value;
        uint32 step;
        uint32 goalStep;
        StringView path;
    } cases[] = {
        {&steps.pelvis->settings.localOffset.y, All::Pelvis, None, "settings.localOffset"},
        {&steps.pelvis->settings.affectIkVertical, All::Pelvis, None, "settings.affectIkVertical"},
        {&steps.chains->settings.chains[4].rotationAlpha, All::Chains, None,
         "settings.chains[4].rotationAlpha"},
        {&steps.stretch->settings.chains[0].lengthScale, All::Stretch, None,
         "settings.chains[0].lengthScale"},
        {&steps.pole->settings.alpha, All::Pole, None, "settings.alpha"},
        {&steps.ik->settings.chains[0].positionAlpha, All::Ik, None,
         "settings.chains[0].positionAlpha"},
        {&steps.pin->settings.scaleOffset.x, All::Pin, None, "settings.scaleOffset"},
        {&steps.filter->settings.responsiveness, All::Filter, None, "settings.responsiveness"},
        {&steps.additive->settings.alpha, All::Additive, None, "settings.alpha"},
        {&steps.root->settings.globalOffset.z, All::Root, None, "settings.globalOffset"},
        {&steps.goal->settings.chains[0].extension, All::Ik, All::Goal,
         "settings.chains[0].extension"},
        {&steps.blend->settings.chains[0].translationAlpha, All::Ik, All::Blend,
         "settings.chains[0].translationAlpha"},
        {&steps.offset->settings.rotationAlpha, All::Ik, All::Offset, "settings.rotationAlpha"},
        {&steps.scale->settings.chains[0].scaleAlongChain, All::Ik, All::Scale,
         "settings.chains[0].scaleAlongChain"},
        {&steps.weapon->settings.rightHandAlpha, All::Ik, All::Weapon, "settings.rightHandAlpha"},
        {&steps.stride->settings.warpSplay, All::Ik, All::Stride, "settings.warpSplay"},
        {&steps.plant->settings.unplantAngle, All::Ik, All::Plant, "settings.unplantAngle"},
        {&steps.floor->settings.chains[0].foot.heel, All::Ik, All::Floor,
         "settings.chains[0].foot.heel"},
        {&steps.floor->settings.toes[1].length, All::Ik, All::Floor, "settings.toes[1].length"},
        {&retarget.sourceScale.scale, None, None, "sourceScale.scale"},
        {&retarget.sourcePoses[0].pelvisOffset.x, None, None, "sourcePoses[0].pelvisOffset"},
        {&retarget.targetPoses[0].pelvisOffset.x, None, None, "targetPoses[0].pelvisOffset"},
    };
    for (const auto& wrong : cases) {
        const float right = *wrong.value;
        for (const float value : {platform::PlatformMath::Infinity<float>(),
                                  platform::PlatformMath::QuietNaN<float>()}) {
            *wrong.value = value;
            const Expected expected[] = {
                {Kind::InvalidSetting, wrong.step, wrong.goalStep, wrong.path}};
            CHECK(HasExactly(scene.Issues(), expected));
        }

        *wrong.value = right;
    }

    const struct {
        Quatd* value;
        uint32 step;
        uint32 goalStep;
        StringView path;
    } turns[] = {
        {&steps.pin->settings.globalRotationOffset, All::Pin, None,
         "settings.globalRotationOffset"},
        {&steps.offset->settings.chains[0].localRotationOffset, All::Ik, All::Offset,
         "settings.chains[0].localRotationOffset"},
        {&retarget.targetPoses[0].rotations[0].rotation, None, None,
         "targetPoses[0].rotations[0].rotation"},
    };
    for (const auto& wrong : turns) {
        const Quatd right = *wrong.value;
        *wrong.value = Quatd(0, 0, 0, 0);
        const Expected expected[] = {
            {Kind::InvalidSetting, wrong.step, wrong.goalStep, wrong.path}};
        CHECK(HasExactly(scene.Issues(), expected));
        // 길이가 1이 아니어도 방향이 있으면 쓸 수 있다.
        *wrong.value = Quatd(0, 0, 3, 4);
        CHECK(scene.Issues().IsEmpty());
        *wrong.value = right;
    }

    CHECK(scene.Issues().IsEmpty() && scene.ready);
}

TEST(PoseRetargetCheck_FindsWrongChainsOfTheSteps) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    const struct {
        Name* chain;
        uint32 step;
        uint32 goalStep;
        StringView path;
    } cases[] = {
        {&steps.chains->settings.chains[1].chain, All::Chains, None, "settings.chains[1].chain"},
        {&steps.stretch->settings.chains[0].chain, All::Stretch, None, "settings.chains[0].chain"},
        {&steps.pole->settings.chains[0].chain, All::Pole, None, "settings.chains[0].chain"},
        {&steps.ik->settings.chains[0].chain, All::Ik, None, "settings.chains[0].chain"},
        {&steps.goal->settings.chains[0].chain, All::Ik, All::Goal, "settings.chains[0].chain"},
        {&steps.blend->settings.chains[0].chain, All::Ik, All::Blend, "settings.chains[0].chain"},
        {&steps.offset->settings.chains[0].chain, All::Ik, All::Offset, "settings.chains[0].chain"},
        {&steps.scale->settings.chains[0].chain, All::Ik, All::Scale, "settings.chains[0].chain"},
        {&steps.stride->settings.chains[0].chain, All::Ik, All::Stride, "settings.chains[0].chain"},
        {&steps.stride->settings.directionChain, All::Ik, All::Stride, "settings.directionChain"},
        {&steps.plant->settings.chains[0].chain, All::Ik, All::Plant, "settings.chains[0].chain"},
        {&steps.floor->settings.toes[1].chain, All::Ik, All::Floor, "settings.toes[1].chain"},
    };
    for (const auto& wrong : cases) {
        const struct {
            Name name;
            Kind kind;
        } names[] = {{Name{}, Kind::MissingChain}, {scene.Intern("tail"), Kind::UnknownChain}};
        for (const auto& name : names) {
            const NameChange changed(*wrong.chain, name.name);
            const Expected expected[] = {{name.kind, wrong.step, wrong.goalStep, wrong.path}};
            CHECK(HasExactly(scene.Issues(), expected));
        }
    }

    // 발가락의 사슬은 목록에도 있어야 한다. 목록의 사슬을 잘못 적으면 그 발가락도 함께 알린다.
    REQUIRE(steps.floor->settings.toes.Size() == 2);
    {
        const NameChange changed(steps.floor->settings.chains[0].chain, scene.Intern("tail"));
        const Expected expected[] = {
            {Kind::UnknownChain, All::Ik, All::Floor, "settings.chains[0].chain"},
            {Kind::StepProblem, All::Ik, All::Floor, "settings.toes[0].chain"},
            {Kind::StepProblem, All::Ik, All::Floor, "settings.toes[1].chain"}};
        CHECK(HasExactly(scene.Issues(), expected));
    }

    // 다른 방식이면 방향 사슬을 쓰지 않는다.
    {
        const NameChange changed(steps.stride->settings.directionChain, Name{});
        steps.stride->settings.directionSource = StrideDirectionSource::Goals;
        CHECK(scene.Issues().IsEmpty());
        steps.stride->settings.directionSource = StrideDirectionSource::Chain;
    }

    // 앞과 겹친 사슬이다. 한 사슬에 발가락은 여럿일 수 있다.
    {
        auto& chains = steps.chains->settings.chains;
        const NameChange third(chains[3].chain, chains[1].chain);
        const NameChange last(chains[4].chain, chains[1].chain);
        const Expected expected[] = {
            {Kind::RepeatedChain, All::Chains, None, "settings.chains[3].chain"},
            {Kind::RepeatedChain, All::Chains, None, "settings.chains[4].chain"}};
        CHECK(HasExactly(scene.Issues(), expected));
    }

    CHECK(scene.Issues().IsEmpty() && scene.ready);
}

TEST(PoseRetargetCheck_FindsMissingBonesAndPoses) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    PoseRetarget& retarget = scene.Retarget();
    const struct {
        Name* name;
        uint32 step;
        uint32 goalStep;
        StringView path;
    } bones[] = {
        {&steps.pin->settings.pins[0].from, All::Pin, None, "settings.pins[0].from"},
        {&steps.pin->settings.pins[0].to, All::Pin, None, "settings.pins[0].to"},
        {&steps.copy->settings.excludedBones[0], All::Copy, None, "settings.excludedBones[0]"},
        {&steps.filter->settings.bones[0], All::Filter, None, "settings.bones[0]"},
        {&steps.floor->settings.toes[1].bone, All::Ik, All::Floor, "settings.toes[1].bone"},
        {&retarget.targetPoses[0].rotations[0].bone, None, None,
         "targetPoses[0].rotations[0].bone"},
    };
    for (const auto& wrong : bones) {
        const NameChange changed(*wrong.name, Name{});
        const Expected expected[] = {{Kind::MissingBone, wrong.step, wrong.goalStep, wrong.path}};
        CHECK(HasExactly(scene.Issues(), expected));
    }

    // 같은 본을 또 돌리면 뒤의 것마다 알린다. 이름이 없는 것끼리는 겹친 것이 아니다.
    {
        Array<RetargetBoneRotation>& rotations = retarget.targetPoses[0].rotations;
        RetargetBoneRotation again;
        again.bone = rotations[0].bone;
        REQUIRE(rotations.TryPushBack(again));
        REQUIRE(rotations.TryPushBack({}));
        REQUIRE(rotations.TryPushBack({}));
        REQUIRE(rotations.TryPushBack(again));
        const Expected expected[] = {
            {Kind::RepeatedBone, None, None, "targetPoses[0].rotations[1].bone"},
            {Kind::MissingBone, None, None, "targetPoses[0].rotations[2].bone"},
            {Kind::MissingBone, None, None, "targetPoses[0].rotations[3].bone"},
            {Kind::RepeatedBone, None, None, "targetPoses[0].rotations[4].bone"}};
        CHECK(HasExactly(scene.Issues(), expected));
        REQUIRE(rotations.TryRemoveAt(1, 4));
    }

    // 비워도 되는 이름이다.
    for (Name* const optional :
         {&steps.copy->settings.startBone, &steps.additive->settings.pose,
          &steps.plant->settings.chains[0].speedCurve, &steps.weapon->settings.ikHandGunBone}) {
        const NameChange changed(*optional, Name{});
        CHECK(scene.Issues().IsEmpty());
    }

    scene.AddPose(RetargetSide::Source, "bent", "head", 0.0f);
    {
        // 더하는 pose는 대상의 것이어야 한다.
        const NameChange changed(steps.additive->settings.pose, scene.Intern("bent"));
        const Expected expected[] = {{Kind::UnknownPose, All::Additive, None, "settings.pose"}};
        CHECK(HasExactly(scene.Issues(), expected));
    }

    CHECK(scene.Issues().IsEmpty() && scene.ready);
}

// 손을 비우면 무기의 IK 본을 적어도 아무 일도 하지 않는다.
TEST(PoseRetargetCheck_NeedsTheHandsOfTheWeapon) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    WeaponGoalStepSettings& weapon = steps.weapon->settings;
    const Name gun = weapon.ikHandGunBone;
    const Name left = weapon.leftIkHandBone;
    const Name right = weapon.rightIkHandBone;
    const NameChange noLeft(weapon.leftHandBone, Name{});
    const NameChange noRight(weapon.rightHandBone, Name{});
    const Expected leftHand = {Kind::MissingBone, All::Ik, All::Weapon, "settings.leftHandBone"};
    const Expected rightHand = {Kind::MissingBone, All::Ik, All::Weapon, "settings.rightHandBone"};
    const struct {
        Name gun;
        bool snaps;
        Name left;
        Name right;
        bool needsLeft;
        bool needsRight;
    } cases[] = {
        {gun, true, left, right, true, true},       {gun, true, Name{}, Name{}, true, true},
        {gun, false, left, Name{}, true, false},    {gun, false, Name{}, right, false, true},
        {Name{}, true, left, Name{}, true, false},  {Name{}, true, Name{}, Name{}, false, false},
        {gun, false, Name{}, Name{}, false, false},
    };
    for (const auto& one : cases) {
        weapon.ikHandGunBone = one.gun;
        weapon.snapsIkHandGun = one.snaps;
        weapon.leftIkHandBone = one.left;
        weapon.rightIkHandBone = one.right;
        const Expected both[] = {leftHand, rightHand};
        const Span<const Expected> all(both);
        const usize first = one.needsLeft ? 0 : 1;
        const usize last = one.needsRight ? 2 : 1;
        CHECK(HasExactly(scene.Issues(), all.Slice(first, last - first)));
    }

    CHECK(scene.ready);
}

// 비우면 rig의 골반이나 루트를 쓰는 칸은 rig에도 없을 때 알린다.
TEST(PoseRetargetCheck_NeedsThePelvisAndTheRoot) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    auto* const pelvis = scene.AddStep<PelvisRetargetStepDefinition>();
    auto* const root = scene.AddStep<RootMotionStepDefinition>();
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    retarget.sourceScale.pivot = RetargetScalePivot::Bone;
    retarget.sourceScale.scale = 2.0f;
    CHECK(scene.Issues().IsEmpty());

    IkRig& source = scene.Rig(RetargetSide::Source);
    IkRig& target = scene.Rig(RetargetSide::Target);
    const Name hips = source.pelvisBone;
    const Name ground = source.rootBone;
    source.pelvisBone = source.rootBone = target.pelvisBone = target.rootBone = Name{};
    root->settings.motion = RootMotionSource::FollowTargetPelvis;
    const Expected every[] = {{Kind::MissingBone, 0, None, "settings.sourceBone"},
                              {Kind::MissingBone, 0, None, "settings.targetBone"},
                              {Kind::MissingBone, 1, None, "settings.sourceRoot"},
                              {Kind::MissingBone, 1, None, "settings.targetRoot"},
                              {Kind::MissingBone, 1, None, "settings.targetPelvis"},
                              {Kind::MissingBone, None, None, "sourceScale.pivotBone"}};
    CHECK(HasExactly(scene.Issues(), every));

    // 쓰지 않는 칸은 비워도 된다.
    root->settings.height = RootHeightSource::Ground;
    retarget.sourceScale.scale = 1.0f;
    const Expected following[] = {every[0], every[1], every[3], every[4]};
    CHECK(HasExactly(scene.Issues(), following));
    root->settings.motion = RootMotionSource::CopySourceRoot;
    retarget.sourceScale.scale = 2.0f;
    retarget.sourceScale.pivot = RetargetScalePivot::Origin;
    const Expected copying[] = {every[0], every[1], every[2], every[3]};
    CHECK(HasExactly(scene.Issues(), copying));

    // 두 rig를 따로 보고, 골반과 루트도 따로 본다.
    source.pelvisBone = hips;
    target.rootBone = ground;
    const Expected apart[] = {every[1], every[2]};
    CHECK(HasExactly(scene.Issues(), apart));

    // step에 적으면 rig의 것은 없어도 된다.
    pelvis->settings.targetBone = hips;
    root->settings.sourceRoot = ground;
    CHECK(scene.Issues().IsEmpty());

    // rig를 읽지 못하면 rig만 알린다.
    pelvis->settings.targetBone = root->settings.sourceRoot = Name{};
    scene.SetRig(RetargetSide::Source, ObjectHandle{});
    scene.SetRig(RetargetSide::Target, ObjectHandle{});
    const Expected none[] = {{Kind::MissingRig, None, None, "sourceRig"},
                             {Kind::MissingRig, None, None, "targetRig"}};
    CHECK(HasExactly(scene.Issues(), none));
    CHECK(scene.ready);
}

// 원본에는 크기가 없어, 크기만 복사하는 핀은 아무 일도 하지 않는다.
TEST(PoseRetargetCheck_FindsAPinThatCopiesNothing) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    PinBoneSettings& pin = steps.pin->settings;
    for (uint32 bits = 0; bits < 16; ++bits) {
        pin.fromSide = (bits & 1) != 0 ? RetargetSide::Source : RetargetSide::Target;
        pin.copiesScale = (bits & 2) != 0;
        pin.copiesTranslation = (bits & 4) != 0;
        pin.copiesRotation = (bits & 8) != 0;
        const Expected expected[] = {{Kind::StepProblem, All::Pin, None, "settings.copiesScale"}};
        CHECK(HasExactly(scene.Issues(), Span<const Expected>(expected).Left(bits == 3 ? 1 : 0)));
    }

    CHECK(scene.ready);
}

// 게임의 step이 자기 구조체와 이름을 검사한다. 글자는 값으로 보지 않는다.
TEST(PoseRetargetCheck_LetsGameStepsCheckTheirSettings) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    lift->bone = scene.Intern("head");
    CHECK(scene.Issues().IsEmpty());

    // 사슬은 고른 쪽의 rig에서 찾는다.
    scene.Rig(RetargetSide::Source).chains[2].name = scene.Intern("only");
    scene.Retarget().chainMap[2].sourceChain = Name{};
    lift->settings.sourceChain = scene.Intern("only");
    CHECK(scene.Issues().IsEmpty());
    lift->settings.sourceChain = scene.Rig(RetargetSide::Target).chains[2].name;
    lift->settings.offset.y = platform::PlatformMath::QuietNaN<float>();
    lift->settings.needsPose = true;
    REQUIRE(lift->settings.note.TryAssign("the lift is too high"));
    scene.AddPose(RetargetSide::Target, "x", "head", 0.0f);
    scene.Retarget().targetPoses[0].name = Name{};
    const Expected expected[] = {{Kind::EmptyPoseName, None, None, "targetPoses[0].name"},
                                 {Kind::InvalidSetting, 0, None, "settings.offset"},
                                 {Kind::UnknownChain, 0, None, "settings.sourceChain"},
                                 {Kind::UnknownPose, 0, None, "settings.poseName"},
                                 {Kind::StepProblem, 0, None, "settings.note"}};
    const Array<PoseRetargetIssue> found = scene.Issues();
    REQUIRE(HasExactly(found, expected));
    CHECK(found[3].message.IsEmpty());
    const struct {
        usize issue;
        StringView text;
    } texts[] = {
        {0, "the retarget pose has no name (targetPoses[0].name)"},
        {4, "the lift is too high (steps[0].settings.note)"},
    };
    for (const auto& one : texts) {
        StringBuilder<16> text(scene.env.allocator);
        AppendPoseRetargetIssue(found[one.issue], text);
        CHECK(text.View() == one.text);
    }

    CHECK(scene.ready);
}

TEST(PoseRetargetCheck_GivesStepsTheRigs) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const Name leftChains[] = {scene.Intern("arm")};
    const Name rightChains[] = {scene.Intern("leg")};
    Array<PoseRetargetIssue> issues(scene.env.allocator);
    RetargetValidateContext context({.assets = scene.registry,
                                     .access = scene.access,
                                     .source = {leftChains, Name{}, Name{}, true},
                                     .target = {rightChains, Name{}, Name{}, true},
                                     .poses = {},
                                     .step = 3,
                                     .goalStep = 1,
                                     .out = issues});
    CHECK(&context.Assets() == &scene.registry && &context.Access() == &scene.access);
    CHECK(context.HasChain(leftChains[0], RetargetSide::Source));
    CHECK(!context.HasChain(leftChains[0]) && context.HasChain(rightChains[0]));
    CHECK(!context.HasChain(Name{}));
    context.NeedRig("rig", scene.assets[RetargetAssetScene::SourcePackage]);
    context.NeedRig("rig", ObjectHandle{});
    context.NeedRig("other", scene.assets[RetargetAssetScene::RetargetPackage]);
    CHECK(context.Finish().IsOk());
    const Expected expected[] = {{Kind::MissingRig, 3, 1, "rig"},
                                 {Kind::UnreadableRig, 3, 1, "other"}};
    CHECK(HasExactly(issues, expected));
}

TEST(PoseRetargetCheck_FindsWrongPoses) {
    RetargetAssetScene scene;
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        const bool isSource = side == RetargetSide::Source;
        for (const StringView name : {"a", "", "b", "a", ""}) {
            scene.AddPose(side, name.IsEmpty() ? StringView("x") : name, "head", 0.0f);
            Array<RetargetPose>& poses =
                isSource ? scene.Retarget().sourcePoses : scene.Retarget().targetPoses;
            if (name.IsEmpty()) {
                poses[poses.Size() - 1].name = Name{};
            }
        }
    }

    scene.Retarget().sourcePose = scene.Intern("b");
    scene.Retarget().targetPose = scene.Intern("b");
    REQUIRE(scene.ready);
    const Expected expected[] = {{Kind::EmptyPoseName, None, None, "sourcePoses[1].name"},
                                 {Kind::RepeatedPoseName, None, None, "sourcePoses[3].name"},
                                 {Kind::EmptyPoseName, None, None, "sourcePoses[4].name"},
                                 {Kind::EmptyPoseName, None, None, "targetPoses[1].name"},
                                 {Kind::RepeatedPoseName, None, None, "targetPoses[3].name"},
                                 {Kind::EmptyPoseName, None, None, "targetPoses[4].name"}};
    CHECK(HasExactly(scene.Issues(), expected));

    scene.Retarget().sourcePoses.Clear();
    scene.Retarget().targetPoses.Clear();
    scene.AddPose(RetargetSide::Source, "from", "head", 0.0f);
    scene.AddPose(RetargetSide::Target, "to", "head", 0.0f);
    scene.Retarget().sourcePose = scene.Intern("to");
    scene.Retarget().targetPose = scene.Intern("from");
    const Expected unknown[] = {{Kind::UnknownPose, None, None, "sourcePose"},
                                {Kind::UnknownPose, None, None, "targetPose"}};
    CHECK(HasExactly(scene.Issues(), unknown));
    scene.Retarget().sourcePose = scene.Intern("from");
    scene.Retarget().targetPose = scene.Intern("to");
    CHECK(scene.Issues().IsEmpty() && scene.ready);
}

TEST(PoseRetargetCheck_FindsWrongChainPairs) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Array<RetargetChainMap>& maps = scene.Retarget().chainMap;
    REQUIRE(maps.Size() == 6);
    // 짝이 없는 줄은 잘못이 아니다.
    maps[0].sourceChain = Name{};
    CHECK(scene.Issues().IsEmpty());
    maps[1].sourceChain = scene.Intern("tail");
    maps[2].targetChain = Name{};
    maps[3].targetChain = scene.Intern("tail");
    maps[4].targetChain = maps[0].targetChain;
    maps[5].targetChain = Name{};
    const Expected expected[] = {{Kind::UnknownChain, None, None, "chainMap[1].sourceChain"},
                                 {Kind::MissingChain, None, None, "chainMap[2].targetChain"},
                                 {Kind::UnknownChain, None, None, "chainMap[3].targetChain"},
                                 {Kind::RepeatedChain, None, None, "chainMap[4].targetChain"},
                                 {Kind::MissingChain, None, None, "chainMap[5].targetChain"}};
    CHECK(HasExactly(scene.Issues(), expected));
    CHECK(scene.ready);

    // 두 rig의 사슬을 따로 견준다.
    RetargetAssetScene other;
    REQUIRE(other.ready);
    const Name tail = other.Intern("tail");
    other.Rig(RetargetSide::Source).chains[2].name = tail;
    const Expected missing[] = {{Kind::UnknownChain, None, None, "chainMap[2].sourceChain"}};
    CHECK(HasExactly(other.Issues(), missing));
    other.Retarget().chainMap[2].sourceChain = tail;
    CHECK(other.Issues().IsEmpty());
}

TEST(PoseRetargetCheck_FindsWrongCurves) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView source;
        StringView target;
    } rows[] = {{"smile", "smile_l"}, {"", "blink"},     {"blink", "blink"}, {"open", ""},
                {"open", "smile_l"},  {"wide", "blink"}, {"", ""},           {"last", "BLINK"}};
    for (const auto& row : rows) {
        RetargetCurveMap map;
        map.source = row.source.IsEmpty() ? Name{} : scene.Intern(row.source);
        map.target = row.target.IsEmpty() ? Name{} : scene.Intern(row.target);
        REQUIRE(scene.Retarget().curves.maps.TryPushBack(map));
    }

    // 소스가 없는 앞의 줄은 넘기지 않으므로 겹친 것이 아니다.
    const Expected expected[] = {{Kind::MissingCurve, None, None, "curves.maps[1].source"},
                                 {Kind::MissingCurve, None, None, "curves.maps[3].target"},
                                 {Kind::RepeatedCurve, None, None, "curves.maps[4].target"},
                                 {Kind::RepeatedCurve, None, None, "curves.maps[5].target"},
                                 {Kind::MissingCurve, None, None, "curves.maps[6].source"},
                                 {Kind::MissingCurve, None, None, "curves.maps[6].target"},
                                 // 앞에 둘이 있어도 한 번만 알린다.
                                 {Kind::RepeatedCurve, None, None, "curves.maps[7].target"}};
    CHECK(HasExactly(scene.Issues(), expected));
    CHECK(scene.ready);
}

TEST(PoseRetargetCheck_FindsWrongStepsAndNames) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    auto* const first = scene.AddStep<PelvisRetargetStepDefinition>();
    scene.AddStepHandle(ObjectHandle{});
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    auto* const last = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    scene.AddGoalStepHandle(2, ObjectHandle{});
    auto* const goal = scene.AddGoalStep<TestLiftGoalStepDefinition>(2);
    REQUIRE(scene.ready);
    last->bone = scene.Intern("head");
    const Expected empty[] = {{Kind::EmptyStep, 1}, {Kind::EmptyStep, 2, 0}};
    CHECK(HasExactly(scene.Issues(), empty));

    // 이름이 없는 것끼리는 겹친 것이 아니다. 꺼진 것의 이름도 본다.
    first->name = goal->name = last->name = scene.Intern("Move");
    ik->name = scene.Intern("IK");
    first->isEnabled = false;
    const Expected repeated[] = {{Kind::EmptyStep, 1},
                                 {Kind::EmptyStep, 2, 0},
                                 {Kind::RepeatedStepName, 2, 1, "name"},
                                 {Kind::RepeatedStepName, 3, None, "name"}};
    CHECK(HasExactly(scene.Issues(), repeated));

    // 꺼진 것의 칸은 보지 않는다. 꺼진 step 안의 목표 step도 같다.
    last->bone = Name{};
    goal->height = platform::PlatformMath::QuietNaN<float>();
    goal->name = Name{};
    const Expected both[] = {{Kind::EmptyStep, 1},
                             {Kind::EmptyStep, 2, 0},
                             {Kind::InvalidSetting, 2, 1, "height"},
                             {Kind::RepeatedStepName, 3, None, "name"},
                             {Kind::MissingBone, 3, None, "bone"}};
    CHECK(HasExactly(scene.Issues(), both));
    last->isEnabled = false;
    goal->isEnabled = false;
    const Expected less[] = {
        {Kind::EmptyStep, 1}, {Kind::EmptyStep, 2, 0}, {Kind::RepeatedStepName, 3, None, "name"}};
    CHECK(HasExactly(scene.Issues(), less));
    goal->isEnabled = true;
    ik->isEnabled = false;
    const Expected least[] = {{Kind::EmptyStep, 1}, {Kind::RepeatedStepName, 3, None, "name"}};
    CHECK(HasExactly(scene.Issues(), least));

    // 그래도 이름은 본다. 다시 켜면 겹친다.
    goal->name = first->name;
    const Expected inside[] = {{Kind::EmptyStep, 1},
                               {Kind::RepeatedStepName, 2, 1, "name"},
                               {Kind::RepeatedStepName, 3, None, "name"}};
    CHECK(HasExactly(scene.Issues(), inside));
    CHECK(scene.ready);
}

// 정의 하나를 두 번 적으면 두 번 돈다. 이름이 있으면 겹친 것이다.
TEST(PoseRetargetCheck_FindsADefinitionListedTwice) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    lift->bone = scene.Intern("head");
    scene.AddStepHandle(scene.StepHandle(0));
    CHECK(scene.Issues().IsEmpty());
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(made->steps.Size() == 2);
    lift->name = scene.Intern("Lift");
    const Expected expected[] = {{Kind::RepeatedStepName, 1, None, "name"}};
    CHECK(HasExactly(scene.Issues(), expected));
    CHECK(scene.ready);
}

// rig가 없거나 읽지 못하면 그 rig의 사슬은 견주지 않는다.
TEST(PoseRetargetCheck_FindsWrongRigs) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    auto* const chains = scene.AddStep<ChainRetargetStepDefinition>();
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    RetargetChainSettings tail;
    tail.chain = scene.Intern("tail");
    REQUIRE(chains->settings.chains.TryPushBack(tail));
    scene.Retarget().chainMap[0].sourceChain = tail.chain;
    const Expected unknown[] = {{Kind::UnknownChain, None, None, "chainMap[0].sourceChain"},
                                {Kind::UnknownChain, 0, None, "settings.chains[0].chain"}};
    CHECK(HasExactly(scene.Issues(), unknown));

    scene.SetRig(RetargetSide::Source, ObjectHandle{});
    const Expected noSource[] = {{Kind::MissingRig, None, None, "sourceRig"},
                                 {Kind::UnknownChain, 0, None, "settings.chains[0].chain"}};
    CHECK(HasExactly(scene.Issues(), noSource));
    scene.SetRig(RetargetSide::Target, ObjectHandle{});
    const Expected none[] = {{Kind::MissingRig, None, None, "sourceRig"},
                             {Kind::MissingRig, None, None, "targetRig"}};
    CHECK(HasExactly(scene.Issues(), none));

    // 비운 사슬은 rig가 없어도 알린다.
    chains->settings.chains[0].chain = Name{};
    const Expected missing[] = {
        none[0], none[1], {Kind::MissingChain, 0, None, "settings.chains[0].chain"}};
    CHECK(HasExactly(scene.Issues(), missing));
    chains->settings.chains[0].chain = tail.chain;

    // 버려져 읽을 수 없는 rig다.
    scene.SetRig(RetargetSide::Source, scene.assets[RetargetAssetScene::SourcePackage]);
    scene.SetRig(RetargetSide::Target, scene.assets[RetargetAssetScene::TargetPackage]);
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(1), ik->rig,
                                         scene.assets[RetargetAssetScene::TargetPackage]);
    CHECK(HasExactly(scene.Issues(), unknown));
    for (const usize package :
         {RetargetAssetScene::SourcePackage, RetargetAssetScene::TargetPackage}) {
        REQUIRE(scene.registry.Discard(scene.access, scene.packages[package].Handle()));
    }

    const Expected unreadable[] = {{Kind::UnreadableRig, None, None, "sourceRig"},
                                   {Kind::UnreadableRig, None, None, "targetRig"},
                                   {Kind::UnreadableRig, 1, None, "rig"}};
    CHECK(HasExactly(scene.Issues(), unreadable));
    CHECK(scene.ready);
}

TEST(PoseRetargetCheck_RejectsOtherObjects) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Array<PoseRetargetIssue> issues(scene.env.allocator);
    for (const ObjectHandle wrong : {ObjectHandle{}, scene.assets[0]}) {
        CHECK(!ValidatePoseRetarget(scene.registry, scene.access, wrong, issues));
        CHECK(!BuildRetargetTemplate(scene.registry, scene.access, wrong, scene.env.allocator));
    }

    CHECK(issues.IsEmpty());
}

// 자리와 설명이 길어 메모리를 더 얻어야 할 때도 실패를 놓치지 않는다.
TEST(PoseRetargetCheck_ReportsMissingMemoryForLongText) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Path =
        "settings.groups[12].entries[34].somethingWithAVeryLongName.anotherThingWithALongName."
        "theLastThingWithAnEvenLongerName";
    constexpr StringView Message = "the settings of the step don't fit together in any useful way";
    test::NFailAllocator failing(scene.env.allocator);
    const auto run = [&]() noexcept {
        Array<PoseRetargetIssue> issues(failing);
        RetargetValidateContext context(
            {scene.registry, scene.access, {}, {}, {}, 0, None, None, issues});
        context.AddProblem(Path, Message);
        auto finished = context.Finish();
        if (!finished) {
            return finished.Error();
        }

        const bool isWhole = issues.Size() == 1 && issues[0].path.View() == Path &&
                             issues[0].message.View() == Message;
        return isWhole ? ErrorCode::None : ErrorCode::CorruptData;
    };
    CHECK(run() == ErrorCode::None);
    const uint64 attempts = failing.Attempts();
    CHECK(attempts >= 4);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        CHECK(run() == ErrorCode::OutOfMemory);
    }

    failing.DisableFailure();
}

// 모든 까닭에 저마다 다른 설명이 있다.
TEST(PoseRetargetCheck_DescribesEveryIssue) {
    constexpr uint8 Count = static_cast<uint8>(Kind::UncopiedStep) + 1;
    const StringView unknown = DescribePoseRetargetIssue(static_cast<Kind>(Count));
    for (uint8 kind = 0; kind < Count; ++kind) {
        const StringView text = DescribePoseRetargetIssue(static_cast<Kind>(kind));
        CHECK(!text.IsEmpty() && text != unknown);
        for (uint8 before = 0; before < kind; ++before) {
            CHECK(text != StringView(DescribePoseRetargetIssue(static_cast<Kind>(before))));
        }
    }
}

} // namespace rocks
