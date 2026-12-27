#include "RetargetAllSteps.h"

#include <Base/InitializerList.h>
#include <IkRig/IkRig.generated.h>
#include <Platform/PlatformMath.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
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
        {&steps.floor->settings.chains[0].chain, All::Ik, All::Floor, "settings.chains[0].chain"},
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
    } rows[] = {
        {"smile", "smile_l"}, {"", "blink"}, {"blink", "blink"}, {"open", ""}, {"open", "smile_l"},
        {"wide", "blink"},    {"", ""}};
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
                                 {Kind::MissingCurve, None, None, "curves.maps[6].target"}};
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

// 모든 까닭에 저마다 다른 설명이 있다.
TEST(PoseRetargetCheck_DescribesEveryIssue) {
    constexpr uint8 Count = static_cast<uint8>(Kind::InvalidSetting) + 1;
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
