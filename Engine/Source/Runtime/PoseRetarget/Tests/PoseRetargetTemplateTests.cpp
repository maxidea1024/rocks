#include "../../IkRig/Tests/IkRigTestSupport.h"
#include "../Private/AdditivePoseStep.h"
#include "../Private/AlignPoleStep.h"
#include "../Private/BlendToSourceGoalStep.h"
#include "../Private/ChainGoalStep.h"
#include "../Private/ChainRetargetStep.h"
#include "../Private/CopySourcePoseStep.h"
#include "../Private/FilterBoneStep.h"
#include "../Private/FloorGoalStep.h"
#include "../Private/IkRetargetStep.h"
#include "../Private/OffsetGoalStep.h"
#include "../Private/PinBoneStep.h"
#include "../Private/RootMotionStep.h"
#include "../Private/ScaleGoalStep.h"
#include "../Private/SpeedPlantGoalStep.h"
#include "../Private/StretchChainStep.h"
#include "../Private/StrideWarpGoalStep.h"
#include "../Private/WeaponGoalStep.h"
#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/IkRig.generated.h>
#include <Object/ValueSame.h>
#include <PoseRetarget/AdditivePoseStepDefinition.generated.h>
#include <PoseRetarget/AlignPoleStepDefinition.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/CopySourcePoseStepDefinition.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PinBoneStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리타깃 에셋의 실행 사본과 저장의 시험이다(Docs/Design/PoseRetarget 5.1·5.6절).
namespace rocks {

namespace pose_retarget_template_tests_file {

using namespace retarget_test;
using ik_test::RigWarnings;
using pose_retarget_fixture::TestLiftGoalStepDefinition;
using pose_retarget_fixture::TestLiftStepDefinition;
using pose_retarget_fixture::TestStepCreation;
using All = AllRetargetSteps;

template <class T>
bool Same(const T& left, const T& right) noexcept {
    return detail::ValueSame<T>::Same(left, right);
}

// steps와 같은 설정의 step을 손으로 만들어 body의 리타깃에 넣는다.
void AddByHand(RetargetAssetScene& scene, const All& steps) noexcept {
    RetargetScene& body = scene.body;
    Allocator& allocator = body.allocator;
    Array<IkRetargetStep::GoalStep> goals(allocator);
    const auto addGoal = [&](Result<UniquePtr<RetargetGoalStep>> step) noexcept {
        REQUIRE(step.IsOk());
        const uint32 index = static_cast<uint32>(goals.Size());
        REQUIRE(goals.TryPushBack({index, EveryRetargetLod, Move(step.Value())}));
    };
    addGoal(ChainGoalStep::Make(steps.goal->settings, allocator));
    addGoal(BlendToSourceGoalStep::Make(steps.blend->settings, allocator));
    addGoal(OffsetGoalStep::Make(steps.offset->settings, allocator));
    addGoal(ScaleGoalStep::Make(steps.scale->settings, allocator));
    addGoal(WeaponGoalStep(steps.weapon->settings, allocator).CloneUnbound(allocator));
    addGoal(StrideWarpGoalStep::Make(steps.stride->settings, allocator));
    addGoal(SpeedPlantGoalStep::Make(steps.plant->settings, allocator));
    addGoal(FloorGoalStep::Make(steps.floor->settings, allocator));

    const auto add = [&](Result<UniquePtr<RetargetStep>> step) noexcept {
        REQUIRE(step.IsOk());
        body.AddStep(Move(step.Value()));
    };
    body.AddPelvis(steps.pelvis->settings);
    body.AddChains(steps.chains->settings.chains.View());
    add(StretchChainStep::Make(steps.stretch->settings, allocator));
    add(AlignPoleStep::Make(steps.pole->settings, allocator));
    auto rig = BuildIkRigTemplate(scene.registry, scene.access,
                                  scene.assets[RetargetAssetScene::TargetPackage], allocator);
    REQUIRE(rig.IsOk());
    add(IkRetargetStep::Make(steps.ik->settings.chains.View(), Move(rig.Value()), Move(goals),
                             allocator));
    add(PinBoneStep::Make(steps.pin->settings, allocator));
    add(CopySourcePoseStep::Make(steps.copy->settings, allocator));
    add(FilterBoneStep::Make(steps.filter->settings, allocator));
    add(AdditivePoseStep::Make(steps.additive->settings, scene.Retarget().targetPoses[0],
                               allocator));
    add(RootMotionStep::Make(steps.root->settings, allocator));
}

bool CopyPose(RetargetPose& to, const RetargetPose& from) noexcept {
    to.name = from.name;
    to.pelvisOffset = from.pelvisOffset;
    return to.rotations.TryAppend(from.rotations.View()).IsOk();
}

} // namespace pose_retarget_template_tests_file

using namespace pose_retarget_template_tests_file;

// 에셋으로 만든 것과 손으로 만든 것의 결과가 bit까지 같다.
TEST(PoseRetargetTemplate_MatchesStepsMadeByHand) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    PoseRetarget& retarget = scene.Retarget();
    scene.AddPose(RetargetSide::Source, "unused", "hand_l", 1.0f);
    scene.AddPose(RetargetSide::Source, "bent", "upperarm_l", 2.0f);
    retarget.sourcePose = scene.Intern("bent");
    retarget.targetPose = scene.Intern("lifted");
    retarget.sourceScale.scale = 1.1f;
    retarget.sourceScale.pivot = RetargetScalePivot::Bone;
    REQUIRE(scene.ready);

    AddByHand(scene, steps);
    RetargetScene& body = scene.body;
    body.retarget->sourceScale = retarget.sourceScale;
    REQUIRE(CopyPose(body.Rig(RetargetSide::Source).pose, retarget.sourcePoses[1]));
    REQUIRE(CopyPose(body.Rig(RetargetSide::Target).pose, retarget.targetPoses[0]));
    Array<IkRigChain>& chains = body.Rig(RetargetSide::Target).chains;
    chains.Clear();
    REQUIRE(chains.TryAppend(scene.Rig(RetargetSide::Target).chains.View()));
    REQUIRE(body.Bind());

    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(!made->name.IsEmpty());
    CHECK(made->target.rootBone == scene.Rig(RetargetSide::Target).rootBone);
    CHECK(made->source.pelvisBone == scene.Rig(RetargetSide::Source).pelvisBone);
    const auto binding = scene.BindTo(made);
    REQUIRE(binding.Get() != nullptr);
    CHECK(binding->Issues().IsEmpty());
    REQUIRE(binding->Steps().Size() == All::StepCount);
    CHECK(body.binding->Steps().Size() == All::StepCount);
    RetargetRunner runner(scene.env.allocator);
    REQUIRE(runner.Bind(binding));
    Array<Transform3f> local(scene.env.allocator);
    REQUIRE(local.TryResize(body.target.Count()));
    RandomStream random(41);
    RetargetCurve curve{scene.Intern("speed_l"), 0.0f};
    for (uint32 frame = 0; frame < 8; ++frame) {
        body.source.ResetPose();
        PoseBody(body.source, random, 0.4, 10.0);
        const Array<Transform3f> component = body.source.PoseComponent();
        curve.value = frame % 4 < 2 ? 0.0f : 100.0f;
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = 1.0 / 30.0;
        input.curves = {&curve, 1};
        CHECK(body.Run(input).rejectedStep == RetargetResult::None);
        CHECK(runner.Run(input, local.View()).rejectedStep == RetargetResult::None);
        for (usize bone = 0; bone < local.Size(); ++bone) {
            CHECK(Same(local[bone], body.local[bone]));
        }
    }

    CHECK(body.ready && scene.ready);
}

// step과 목표 step의 번호와 LOD는 에셋의 것이다.
TEST(PoseRetargetTemplate_KeepsTheNumbersOfTheAsset) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    scene.AddStepHandle(ObjectHandle{});
    auto* const off = scene.AddStep<PelvisRetargetStepDefinition>();
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    scene.AddGoalStepHandle(3, ObjectHandle{});
    auto* const goalOff = scene.AddGoalStep<TestLiftGoalStepDefinition>(3);
    auto* const goal = scene.AddGoalStep<TestLiftGoalStepDefinition>(3);
    REQUIRE(scene.ready);
    off->isEnabled = goalOff->isEnabled = false;
    lift->bone = scene.Intern("missing");
    lift->lodLimit = 2;
    ik->lodLimit = 1;
    goal->lodLimit = 0;
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(warnings.Count() == 2);
    CHECK(warnings.CountWith("the step entry is empty (steps[0])") == 1);
    CHECK(warnings.CountWith("the step entry is empty (steps[3].goalSteps[0])") == 1);
    REQUIRE(made->steps.Size() == 2);
    CHECK(made->steps[0].index == 2 && made->steps[0].lodLimit == 2);
    CHECK(made->steps[1].index == 3 && made->steps[1].lodLimit == 1);
    const auto binding = scene.BindTo(made);
    REQUIRE(binding.Get() != nullptr);
    REQUIRE(binding->Steps().Size() == 1 && binding->Issues().Size() == 1);
    CHECK(binding->Steps()[0].index == 3);
    CHECK(binding->Issues()[0].step == 2);

    // 목표 step은 LOD 0에서만 돈다. 다른 LOD의 결과가 목표 step이 없는 것과 같다.
    RetargetRunner runner(scene.env.allocator);
    REQUIRE(runner.Bind(binding));
    Array<Transform3f> locals[] = {Array<Transform3f>(scene.env.allocator),
                                   Array<Transform3f>(scene.env.allocator),
                                   Array<Transform3f>(scene.env.allocator)};
    const Array<Transform3f> component = scene.body.source.PoseComponent();
    for (uint32 lod = 0; lod < 3; ++lod) {
        REQUIRE(locals[lod].TryResize(scene.body.target.Count()));
        RetargetInput input;
        input.source = component.View();
        input.lod = lod;
        CHECK(runner.Run(input, locals[lod].View()).rejectedStep == RetargetResult::None);
    }

    CHECK(!Same(locals[0], locals[1]));
    CHECK(scene.ready);
}

// 모듈 밖에서 만든 step도 같은 길로 만든다. 만들지 못한 것만 빠지고 까닭을 알린다.
TEST(PoseRetargetTemplate_UsesStepsOfOtherModules) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    (void)scene.AddStep<IkRetargetStepDefinition>();
    auto* const goal = scene.AddGoalStep<TestLiftGoalStepDefinition>(1);
    REQUIRE(scene.ready);
    lift->bone = scene.Intern("head");
    const struct {
        TestStepCreation step;
        TestStepCreation goalStep;
        usize steps;
        StringView text;
    } cases[] = {
        {TestStepCreation::Works, TestStepCreation::Works, 2, {}},
        {TestStepCreation::Fails, TestStepCreation::Works, 1,
         "can't be created: Unsupported (steps[0])"},
        {TestStepCreation::GivesNothing, TestStepCreation::Works, 1,
         "can't be created: NotFound (steps[0])"},
        {TestStepCreation::Works, TestStepCreation::Fails, 2,
         "can't be created: Unsupported (steps[1].goalSteps[0])"},
        {TestStepCreation::Works, TestStepCreation::GivesNothing, 2,
         "can't be created: NotFound (steps[1].goalSteps[0])"},
    };
    for (const auto& one : cases) {
        lift->creation = one.step;
        goal->creation = one.goalStep;
        RigWarnings warnings;
        REQUIRE(warnings.ready);
        const auto made = scene.Build();
        REQUIRE(made.Get() != nullptr && made->steps.Size() == one.steps);
        CHECK(made->steps[one.steps - 1].index == 1);
        CHECK(warnings.Count() == (one.text.IsEmpty() ? 0 : 1));
        CHECK(warnings.CountWith(one.text) == warnings.Count());
        const auto binding = scene.BindTo(made);
        REQUIRE(binding.Get() != nullptr && binding->Steps().Size() == one.steps);
    }
}

TEST(PoseRetargetTemplate_LeavesOutWhatItCantUse) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    PoseRetarget& retarget = scene.Retarget();
    scene.AddPose(RetargetSide::Source, "bent", "head", 2.0f);
    scene.AddPose(RetargetSide::Source, "bent", "hand_l", 5.0f);
    retarget.sourcePose = scene.Intern("bent");
    retarget.targetPose = scene.Intern("missing");
    steps.additive->settings.pose = retarget.targetPose;
    {
        RigWarnings warnings;
        REQUIRE(warnings.ready);
        const auto made = scene.Build();
        REQUIRE(made.Get() != nullptr);
        // 같은 이름이면 앞의 pose이고, 없는 이름이면 기준 pose다.
        CHECK(made->source.pose.name == retarget.sourcePose);
        CHECK(made->source.pose.pelvisOffset.z == 2.0f);
        CHECK(made->source.pose.rotations.Size() == 1);
        CHECK(made->target.pose.name == Name{} && made->target.pose.rotations.IsEmpty());
        CHECK(warnings.CountWith("the retarget pose is not in the list (targetPose)") == 1);
        CHECK(warnings.CountWith("the retarget pose is not in the list "
                                 "(steps[8].settings.pose)") == 1);
        CHECK(warnings.CountWith("(sourcePoses[1].name)") == 1);
        CHECK(warnings.CountWith("can't be created: NotFound (steps[8])") == 1);
        CHECK(warnings.Count() == 4);
        REQUIRE(made->steps.Size() == All::StepCount - 1);
        CHECK(made->steps[8].index == All::Root);
    }

    // 이름을 비운 step은 남고, 연결할 때 말없이 쉰다.
    steps.additive->settings.pose = Name{};
    retarget.targetPose = Name{};
    REQUIRE(retarget.sourcePoses.TryRemoveAt(1, 1));
    {
        RigWarnings warnings;
        REQUIRE(warnings.ready);
        const auto made = scene.Build();
        REQUIRE(made.Get() != nullptr && made->steps.Size() == All::StepCount);
        CHECK(warnings.Count() == 0);
        const auto binding = scene.BindTo(made);
        REQUIRE(binding.Get() != nullptr);
        CHECK(binding->Steps().Size() == All::StepCount - 1 && binding->Issues().IsEmpty());
    }

    // rig의 쓸 수 없는 사슬은 빠진다.
    scene.Rig(RetargetSide::Source).chains[0].endBone = Name{};
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(made->source.chains.Size() == 5 && made->target.chains.Size() == 6);
    CHECK(scene.ready);
}

// 커브와 사슬의 짝은 적은 그대로 옮긴다.
TEST(PoseRetargetTemplate_CopiesTheRest) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    retarget.curves.copiesSource = true;
    REQUIRE(retarget.curves.maps.TryPushBack({scene.Intern("smile"), scene.Intern("smile_l")}));
    retarget.sourceScale.scale = 2.0f;
    retarget.sourceScale.isPivotOnFloor = true;
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(Same(made->curves, retarget.curves));
    CHECK(Same(made->sourceScale, retarget.sourceScale));
    CHECK(Same(made->chainMap, retarget.chainMap) && made->chainMap.Size() == 6);
    CHECK(Same(made->source.chains, scene.Rig(RetargetSide::Source).chains));
    CHECK(Same(made->target.chains, scene.Rig(RetargetSide::Target).chains));
    CHECK(made->steps.IsEmpty());
}

// 같은 rig는 한 번만 만든다. 그래서 rig의 잘못도 한 번만 나온다.
TEST(PoseRetargetTemplate_BuildsEachRigOnce) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Problem = "the excluded bone has no name";
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        REQUIRE(scene.Rig(side).excludedBones.TryPushBack(Name{}));
    }

    const ObjectHandle source = scene.assets[RetargetAssetScene::SourcePackage];
    const ObjectHandle target = scene.assets[RetargetAssetScene::TargetPackage];
    (void)scene.AddStep<IkRetargetStepDefinition>();
    auto* const second = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(1), second->rig, target);
    {
        RigWarnings warnings;
        REQUIRE(warnings.ready && scene.Build().Get() != nullptr);
        CHECK(warnings.CountWith(Problem) == 2 && warnings.Count() == 2);
    }

    // 자기 rig를 고른 IK step은 그 rig의 목표와 솔버를 쓴다. 원본 rig에는 목표가 없어 쉰다.
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(1), second->rig, source);
    scene.SetRig(RetargetSide::Source, target);
    {
        RigWarnings warnings;
        REQUIRE(warnings.ready);
        const auto made = scene.Build();
        REQUIRE(made.Get() != nullptr);
        CHECK(warnings.CountWith(Problem) == 2);
        const auto binding = scene.BindTo(made);
        REQUIRE(binding.Get() != nullptr);
        REQUIRE(binding->Steps().Size() == 1);
        CHECK(binding->Steps()[0].index == 0);
    }

    CHECK(scene.ready);
}

TEST(PoseRetargetTemplate_NeedsBothRigs) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        const ObjectHandle rig =
            scene.assets[side == RetargetSide::Source ? RetargetAssetScene::SourcePackage
                                                      : RetargetAssetScene::TargetPackage];
        scene.SetRig(side, ObjectHandle{});
        const auto made = BuildRetargetTemplate(scene.registry, scene.access,
                                                scene.assets[RetargetAssetScene::RetargetPackage],
                                                scene.env.allocator);
        CHECK(!made && made.Error() == ErrorCode::NotFound);
        scene.SetRig(side, rig);
    }

    CHECK(scene.Build().Get() != nullptr);

    // IK step의 rig만 읽지 못하면 그 step만 빠진다.
    const ObjectHandle target = scene.assets[RetargetAssetScene::TargetPackage];
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(0), ik->rig, target);
    scene.SetRig(RetargetSide::Target, scene.assets[RetargetAssetScene::SourcePackage]);
    REQUIRE(scene.registry.Discard(scene.access,
                                   scene.packages[RetargetAssetScene::TargetPackage].Handle()));
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(made->steps.IsEmpty());
    CHECK(warnings.CountWith("the IK Rig can't be read (steps[0].rig)") == 1);
    CHECK(warnings.CountWith("the step can't be created") == 1);
    scene.SetRig(RetargetSide::Target, ObjectHandle{});
    CHECK(scene.ready);
}

// 실행 사본은 에셋이 바뀌거나 없어져도 그대로다.
TEST(PoseRetargetTemplate_LivesWithoutTheAsset) {
    RetargetAssetScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    steps.chains->settings.chains.Clear();
    steps.floor->settings.toes.Clear();
    scene.Retarget().chainMap.Clear();
    for (usize index = RetargetAssetScene::PackageCount; index > 0; --index) {
        REQUIRE(scene.registry.Discard(scene.access, scene.packages[index - 1].Handle()));
        scene.packages[index - 1] = RootRef<Object>();
    }

    REQUIRE(scene.registry.Collect(scene.access));
    for (const ObjectHandle asset : scene.assets) {
        REQUIRE(asset_test::Pointer<Object>(scene.registry, asset) == nullptr);
    }

    const auto binding = scene.BindTo(made);
    REQUIRE(binding.Get() != nullptr);
    CHECK(binding->Issues().IsEmpty() && binding->Steps().Size() == All::StepCount);
    CHECK(binding->ChainPairs().Size() == 6);
}

TEST(PoseRetargetTemplate_ReportsMissingMemory) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.AddStepHandle(ObjectHandle{});
    scene.AddPose(RetargetSide::Source, "bent", "head", 0.0f);
    PoseRetarget& retarget = scene.Retarget();
    retarget.sourcePose = scene.Intern("bent");
    retarget.targetPose = scene.Intern("lifted");
    steps.pin->settings.pins[0].to = Name{};
    steps.plant->settings.chains[0].chain = Name{};
    steps.floor->name = steps.pelvis->name = scene.Intern("Same");
    REQUIRE(retarget.curves.maps.TryPushBack({}));
    steps.chains->name = scene.Intern("Chains");
    steps.ik->name = scene.Intern("IK");
    const uint32 parent = scene.AddProfile("Parent");
    const uint32 child = scene.AddProfile("Child", "Parent");
    scene.Profile(child).isActiveByDefault = true;
    scene.Override(parent, "IK", "arm_r", "positionAlpha", "0.5");
    scene.Override(parent, "IK", "arm_r", "missing", "0.5");
    scene.Override(child, "Chains", "arm_l", "rotationMode", "CopyLocal");
    scene.Override(child, "Chains", "tail", "rotationMode", "CopyLocal");
    scene.Override(child, "Chains", "", "settings.chains[1].rotationAlpha", "high");
    scene.Override(child, "Missing", "", "isEnabled", "true");
    steps.goal->name = scene.Intern("Goal");
    scene.Override(child, "Goal", "arm_l", "offset.z", "3");
    // 이은 줄과, 이름이 틀린 게임 값도 같은 길을 지난다.
    (void)scene.AddGameValue("aim", RetargetGameValueKind::Vector);
    (void)scene.AddGameValue("", RetargetGameValueKind::Vector);
    scene.Drive(child, "Goal", "arm_l", "offset", "", "aim");
    scene.Drive(child, "Goal", "", "isEnabled", "goal", "", "false");
    scene.Drive(child, "Goal", "arm_l", "extension", "", "aim");
    scene.Override(child, "Goal", "", "settings.chains[0].offset.y", "1");
    REQUIRE(scene.ready);
    const RigWarnings warnings;
    REQUIRE(warnings.ready);
    test::NFailAllocator failing(scene.env.allocator);
    const auto count = [&](auto&& run) noexcept {
        failing.DisableFailure();
        CHECK(run() == ErrorCode::None);
        const uint64 attempts = failing.Attempts();
        CHECK(attempts > 0);
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            CHECK(run() == ErrorCode::OutOfMemory);
        }

        failing.DisableFailure();
    };
    count([&]() noexcept {
        Array<PoseRetargetIssue> issues(failing);
        auto checked =
            ValidatePoseRetarget(scene.registry, scene.access,
                                 scene.assets[RetargetAssetScene::RetargetPackage], issues);
        return checked ? ErrorCode::None : checked.Error();
    });
    count([&]() noexcept {
        auto made =
            BuildRetargetTemplate(scene.registry, scene.access,
                                  scene.assets[RetargetAssetScene::RetargetPackage], failing);
        return made ? ErrorCode::None : made.Error();
    });
}

// 저장하고 다시 읽어도 설정이 모두 같다.
TEST(PoseRetargetAsset_KeepsValuesThroughSaving) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        RetargetProfileScene scene(kind);
        const All steps(scene);
        REQUIRE(steps.ready);
        PoseRetarget& retarget = scene.Retarget();
        scene.AddPose(RetargetSide::Source, "bent", "head", 2.0f);
        retarget.sourcePose = scene.Intern("bent");
        retarget.targetPose = scene.Intern("lifted");
        retarget.sourceScale.scale = 1.5f;
        REQUIRE(retarget.curves.maps.TryPushBack({scene.Intern("a"), scene.Intern("b")}));
        steps.pole->name = scene.Intern("Pole");
        steps.pole->lodLimit = 2;
        steps.weapon->isEnabled = false;
        steps.weapon->name = scene.Intern("Gun");
        const uint32 armed = scene.AddProfile("Armed", "Usual");
        RetargetProfile& profile = scene.Profile(armed);
        profile.isActiveByDefault = profile.changesSourcePose = true;
        profile.sourcePose = profile.targetPose = scene.Intern("bent");
        scene.Override(armed, "Gun", "", "isEnabled", "true");
        scene.Drive(armed, "Pole", "arm_l", "angleOffset", "bend", "aim", "5");
        (void)scene.AddGameValue("aim", RetargetGameValueKind::Number);
        scene.Link<IkRetargetStepDefinition>(scene.StepHandle(All::Ik), steps.ik->rig,
                                             scene.assets[RetargetAssetScene::SourcePackage]);
        REQUIRE(scene.ready);
        const PackageWriteOptions options =
            kind == PackageKind::Editor ? asset_test::EditorOptions() : asset_test::CookedOptions();
        constexpr usize Count = RetargetAssetScene::PackageCount;
        Array<uint8> files[Count] = {Array<uint8>(scene.env.allocator),
                                     Array<uint8>(scene.env.allocator),
                                     Array<uint8>(scene.env.allocator)};
        for (usize index = 0; index < Count; ++index) {
            files[index] = asset_test::Write(scene.env.allocator, scene.registry,
                                             scene.packages[index].Handle(), options);
            REQUIRE(!files[index].IsEmpty());
        }

        ObjectRegistry& target = *scene.env.target;
        RootRef<Object> roots[Count];
        ObjectHandle handles[Count];
        REQUIRE(asset_test::LoadAll(scene.env, target, files, kind, nullptr, roots, handles));
        ObjectHandle assets[Count];
        for (usize index = 0; index < Count; ++index) {
            auto found = target.FindObject(target.OwnerAccess(), handles[index], StringView());
            REQUIRE(found);
            assets[index] = found.Value();
        }

        const PoseRetarget* const loaded = asset_test::Pointer<PoseRetarget>(target, assets[2]);
        REQUIRE(loaded != nullptr && loaded->steps.View().Size() == All::StepCount);
        CHECK(loaded->sourceRig.Handle() == assets[0] && loaded->targetRig.Handle() == assets[1]);
        CHECK(loaded->sourcePose == retarget.sourcePose);
        CHECK(loaded->targetPose == retarget.targetPose);
        CHECK(Same(loaded->sourcePoses, retarget.sourcePoses));
        CHECK(Same(loaded->targetPoses, retarget.targetPoses));
        CHECK(Same(loaded->chainMap, retarget.chainMap));
        CHECK(Same(loaded->sourceScale, retarget.sourceScale));
        CHECK(Same(loaded->curves, retarget.curves));
        CHECK(Same(loaded->profiles, retarget.profiles) && loaded->profiles.Size() == 1);
        CHECK(Same(loaded->gameValues, retarget.gameValues) && loaded->gameValues.Size() == 1);
        const auto same = [&](ObjectHandle handle, const auto& original) noexcept {
            using Definition = RemoveCvRefT<decltype(original)>;
            const auto* const read = asset_test::Pointer<Definition>(target, handle);
            return read != nullptr && read->isEnabled == original.isEnabled &&
                   read->name == original.name && read->lodLimit == original.lodLimit &&
                   Same(read->settings, original.settings);
        };
        const Span<const ObjectHandle> made = loaded->steps.View();
        CHECK(same(made[All::Pelvis], *steps.pelvis) && same(made[All::Chains], *steps.chains));
        CHECK(same(made[All::Stretch], *steps.stretch) && same(made[All::Pole], *steps.pole));
        CHECK(same(made[All::Ik], *steps.ik) && same(made[All::Pin], *steps.pin));
        CHECK(same(made[All::Copy], *steps.copy) && same(made[All::Filter], *steps.filter));
        CHECK(same(made[All::Additive], *steps.additive) && same(made[All::Root], *steps.root));
        const auto* const ik = asset_test::Pointer<IkRetargetStepDefinition>(target, made[All::Ik]);
        REQUIRE(ik != nullptr && ik->goalSteps.View().Size() == All::GoalStepCount);
        CHECK(ik->rig.Handle() == assets[0]);
        const Span<const ObjectHandle> goals = ik->goalSteps.View();
        CHECK(same(goals[All::Goal], *steps.goal) && same(goals[All::Blend], *steps.blend));
        CHECK(same(goals[All::Offset], *steps.offset) && same(goals[All::Scale], *steps.scale));
        CHECK(same(goals[All::Weapon], *steps.weapon) && same(goals[All::Stride], *steps.stride));
        CHECK(same(goals[All::Plant], *steps.plant) && same(goals[All::Floor], *steps.floor));
        steps.floor->settings.toes[1].yawOffset = 1.0f;
        CHECK(!same(goals[All::Floor], *steps.floor));
    }
}

} // namespace rocks
