#include "IkRigTestSupport.h"

#include <Base/InitializerList.h>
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
#include <Object/ValueSame.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// rig 에셋의 검사, 저장, 실행 사본의 시험이다(Docs/Design/IkRig 5.1·5.5절).
namespace rocks {

namespace ik_rig_asset_tests_file {

using namespace ik_test;
using ik_rig_fixture::TestIkCreation;
using ik_rig_fixture::TestLiftIkSolverDefinition;
using Kind = IkRigIssue::Kind;

constexpr uint32 None = IkRigIssue::None;

// 잘못 하나와 그 자리다.
struct Expected {
    Kind kind;
    uint32 goal = None;
    uint32 solver = None;
    StringView field = {};
    uint32 item = None;
    StringView itemField = {};
    uint32 chain = None;
};

// 틀린 값 하나를 넣을 칸과 그 이름이다.
struct ValueCase {
    float* value;
    uint32 solver;
    StringView field;
    StringView itemField = {};
};

bool HasExactly(const Array<IkRigIssue>& found, Span<const Expected> expected) noexcept {
    if (found.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < found.Size(); ++index) {
        const IkRigIssue& issue = found[index];
        const Expected& wanted = expected[index];
        if (issue.kind != wanted.kind || issue.goal != wanted.goal ||
            issue.solver != wanted.solver || issue.chain != wanted.chain ||
            StringView(issue.field) != wanted.field || issue.item != wanted.item ||
            StringView(issue.itemField) != wanted.itemField) {
            return false;
        }
    }

    return true;
}

// 솔버를 종류마다 하나씩, 모든 칸을 맞게 채운다.
struct AllSolvers {
    explicit AllSolvers(RigScene& scene) noexcept {
        scene.AddGoal("hand", "RightHand");
        scene.AddGoal("foot", "LeftFoot");
        limb = scene.AddSolver<LimbIkSolverDefinition>();
        stretch = scene.AddSolver<StretchLimbIkSolverDefinition>();
        pole = scene.AddSolver<PoleIkSolverDefinition>();
        body = scene.AddSolver<BodyMoverIkSolverDefinition>();
        placed = scene.AddSolver<SetTransformIkSolverDefinition>();
        full = scene.AddSolver<FullBodyIkSolverDefinition>();
        if (limb == nullptr || stretch == nullptr || pole == nullptr || body == nullptr ||
            placed == nullptr || full == nullptr) {
            return;
        }

        const Name hand = scene.Intern("hand");
        const Name foot = scene.Intern("foot");
        limb->settings.startBone = scene.Intern("RightUpperArm");
        limb->settings.endBone = scene.Intern("RightHand");
        limb->settings.goal = hand;
        stretch->settings.startBone = scene.Intern("LeftThigh");
        stretch->settings.endBone = scene.Intern("LeftFoot");
        stretch->settings.goal = foot;
        StretchLimbIkBone calf;
        calf.bone = scene.Intern("LeftCalf");
        pole->settings.startBone = scene.Intern("RightUpperArm");
        pole->settings.endBone = scene.Intern("RightHand");
        pole->settings.goal = hand;
        body->settings.bodyBone = scene.Intern("Pelvis");
        BodyMoverIkGoal follow;
        follow.goal = foot;
        placed->settings.bone = scene.Intern("Head");
        placed->settings.goal = hand;
        full->settings.rootBone = scene.Intern("Pelvis");
        FullBodyIkGoal reach;
        reach.goal = hand;
        FullBodyIkBone spine;
        spine.bone = scene.Intern("Spine");
        ready = scene.ready && stretch->settings.bones.TryPushBack(calf).IsOk() &&
                body->settings.goals.TryPushBack(follow).IsOk() &&
                full->settings.goals.TryPushBack(reach).IsOk() &&
                full->settings.bones.TryPushBack(spine).IsOk() &&
                scene.Rig().excludedBones.TryPushBack(scene.Intern("Chest")).IsOk();
    }

    LimbIkSolverDefinition* limb = nullptr;
    StretchLimbIkSolverDefinition* stretch = nullptr;
    PoleIkSolverDefinition* pole = nullptr;
    BodyMoverIkSolverDefinition* body = nullptr;
    SetTransformIkSolverDefinition* placed = nullptr;
    FullBodyIkSolverDefinition* full = nullptr;
    bool ready = false;
};

} // namespace ik_rig_asset_tests_file

using namespace ik_rig_asset_tests_file;

TEST(IkRigAsset_AcceptsACompleteRig) {
    RigScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    const AllSolvers solvers(scene);
    REQUIRE(solvers.ready);
    CHECK(scene.Issues().IsEmpty());
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(warnings.Count() == 0);
    CHECK(made->Goals().Size() == 2 && made->Solvers().Size() == 6);
    CHECK(made->ExcludedBones().Size() == 1);
    CHECK(!made->AssetName().IsEmpty());
    const auto binding = scene.BindTo(made, scene.body);
    REQUIRE(binding.Get() != nullptr);
    CHECK(binding->Issues().IsEmpty() && binding->Solvers().Size() == 6);
}

TEST(IkRigAsset_FindsWrongGoals) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("hand", "RightHand");
    scene.AddGoal("", "LeftFoot");
    scene.AddGoal("hand", "LeftHand");
    scene.AddGoal("head", "");
    scene.AddGoal("foot", "LeftFoot");
    scene.AddGoal("", "");
    REQUIRE(scene.ready);
    REQUIRE(scene.Rig().excludedBones.TryPushBack(scene.Intern("Chest")));
    REQUIRE(scene.Rig().excludedBones.TryPushBack(Name{}));
    const Expected expected[] = {
        {.kind = Kind::EmptyGoalName, .goal = 1}, {.kind = Kind::RepeatedGoalName, .goal = 2},
        {.kind = Kind::EmptyGoalBone, .goal = 3}, {.kind = Kind::EmptyGoalName, .goal = 5},
        {.kind = Kind::EmptyGoalBone, .goal = 5}, {.kind = Kind::UnusedGoal, .goal = 0},
        {.kind = Kind::UnusedGoal, .goal = 4},    {.kind = Kind::EmptyExcludedBone, .item = 1}};
    CHECK(HasExactly(scene.Issues(), expected));

    // 틀린 목표만 빠진다. 이름이 겹치면 앞의 것이 남는다.
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(warnings.Count() == 8);
    CHECK(warnings.CountWith("no solver uses the goal (goals[4])") == 1);
    CHECK(warnings.CountWith("an earlier goal has the same name (goals[2])") == 1);
    CHECK(warnings.CountWith("the excluded bone has no name (excludedBones[1])") == 1);
    REQUIRE(made->Goals().Size() == 2);
    CHECK(made->Goals()[0].bone == scene.Intern("RightHand"));
    CHECK(made->FindGoal(scene.Intern("hand")) == 0);
    CHECK(made->FindGoal(scene.Intern("foot")) == 1);
    CHECK(made->FindGoal(scene.Intern("head")) == -1 && made->FindGoal(Name{}) == -1);
    CHECK(made->ExcludedBones().Size() == 1);
}

// 리타깃이 쓰는 사슬이다. 이름과 두 본이 있고 이름이 겹치지 않은 것만 남는다.
TEST(IkRigAsset_FindsWrongChains) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.FillTwoLimbs();
    const auto add = [&](StringView name, StringView start, StringView end,
                         StringView goal) noexcept {
        const auto nameOf = [&](StringView text) noexcept {
            return text.IsEmpty() ? Name{} : scene.Intern(text);
        };
        IkRigChain chain;
        chain.name = nameOf(name);
        chain.startBone = nameOf(start);
        chain.endBone = nameOf(end);
        chain.goal = nameOf(goal);
        scene.ready = scene.ready && scene.Rig().chains.TryPushBack(chain).IsOk();
    };
    add("arm", "", "RightHand", "hand");
    add("arm", "RightUpperArm", "RightHand", "hand");
    add("spine", "Spine", "Chest", "");
    add("arm", "LeftUpperArm", "LeftHand", "");
    add("", "Head", "Head", "");
    add("leg", "LeftThigh", "LeftFoot", "nothing");
    add("claw", "RightHand", "RightHand", "hand");
    add("tail", "Pelvis", "", "");
    // 이름이 겹쳐 빠지는 사슬은 목표를 함께 쓰는 것으로 세지 않는다.
    add("arm", "LeftUpperArm", "LeftHand", "foot");
    add("toe", "LeftFoot", "LeftFoot", "foot");
    scene.Rig().pelvisBone = scene.Intern("Pelvis");
    scene.Rig().rootBone = scene.Intern("Root");
    REQUIRE(scene.ready);
    const Expected expected[] = {
        {.kind = Kind::EmptyChainBone, .field = "startBone", .chain = 0},
        {.kind = Kind::RepeatedChainName, .field = "name", .chain = 3},
        {.kind = Kind::EmptyChainName, .field = "name", .chain = 4},
        {.kind = Kind::UnknownChainGoal, .field = "goal", .chain = 5},
        {.kind = Kind::SharedChainGoal, .field = "goal", .chain = 6},
        {.kind = Kind::EmptyChainBone, .field = "endBone", .chain = 7},
        {.kind = Kind::RepeatedChainName, .field = "name", .chain = 8},
    };
    CHECK(HasExactly(scene.Issues(), expected));
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(warnings.Count() == 7);
    CHECK(warnings.CountWith("(chains[7].endBone)") == 1);
    CHECK(warnings.CountWith("an earlier chain has the same goal (chains[6].goal)") == 1);
    const StringView kept[] = {"arm", "spine", "leg", "claw", "toe"};
    REQUIRE(made->Chains().Size() == 5);
    for (usize index = 0; index < 5; ++index) {
        CHECK(made->Chains()[index].name == scene.Intern(kept[index]));
    }

    CHECK(made->Chains()[0].startBone == scene.Intern("RightUpperArm"));
    CHECK(made->Chains()[0].goal == scene.Intern("hand"));
    CHECK(made->PelvisBone() == scene.Intern("Pelvis"));
    CHECK(made->RootBone() == scene.Intern("Root"));
}

// 본이 없는 목표는 어차피 빠지므로, 뒤에 오는 같은 이름의 목표를 막지 않는다.
TEST(IkRigAsset_ComparesOnlyUsableGoals) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("hand", "");
    scene.AddGoal("hand", "RightHand");
    scene.AddGoal("hand", "LeftHand");
    const Expected expected[] = {{.kind = Kind::EmptyGoalBone, .goal = 0},
                                 {.kind = Kind::RepeatedGoalName, .goal = 2},
                                 {.kind = Kind::UnusedGoal, .goal = 1}};
    CHECK(HasExactly(scene.Issues(), expected));
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr && made->Goals().Size() == 1);
    CHECK(made->Goals()[0].bone == scene.Intern("RightHand"));
}

// 꺼진 솔버가 쓰는 목표는 쓰는 것으로 센다. 비었거나 모르는 목표를 적은 솔버는 아무것도 쓰지
// 않는다.
TEST(IkRigAsset_FindsUnusedGoals) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.FillTwoLimbs();
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    auto* const arm =
        asset_test::Pointer<LimbIkSolverDefinition>(scene.registry, scene.Rig().solvers.View()[0]);
    REQUIRE(arm != nullptr);
    arm->isEnabled = false;
    CHECK(scene.Issues().IsEmpty());
    arm->settings.goal = scene.Intern("foot");
    const Expected expected[] = {{.kind = Kind::UnusedGoal, .goal = 0}};
    CHECK(HasExactly(scene.Issues(), expected));
}

TEST(IkRigAsset_FindsUnsetSolverFields) {
    RigScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddSolver<LimbIkSolverDefinition>() != nullptr);
    REQUIRE(scene.AddSolver<StretchLimbIkSolverDefinition>() != nullptr);
    REQUIRE(scene.AddSolver<PoleIkSolverDefinition>() != nullptr);
    REQUIRE(scene.AddSolver<BodyMoverIkSolverDefinition>() != nullptr);
    REQUIRE(scene.AddSolver<SetTransformIkSolverDefinition>() != nullptr);
    REQUIRE(scene.AddSolver<FullBodyIkSolverDefinition>() != nullptr);
    const Expected expected[] = {
        {Kind::MissingBone, None, 0, "settings.startBone"},
        {Kind::MissingBone, None, 0, "settings.endBone"},
        {Kind::MissingGoal, None, 0, "settings.goal"},
        {Kind::MissingBone, None, 1, "settings.startBone"},
        {Kind::MissingBone, None, 1, "settings.endBone"},
        {Kind::MissingGoal, None, 1, "settings.goal"},
        {Kind::MissingBone, None, 2, "settings.startBone"},
        {Kind::MissingBone, None, 2, "settings.endBone"},
        {Kind::MissingGoal, None, 2, "settings.goal"},
        {Kind::MissingBone, None, 3, "settings.bodyBone"},
        {Kind::EmptyList, None, 3, "settings.goals"},
        {Kind::MissingBone, None, 4, "settings.bone"},
        {Kind::MissingGoal, None, 4, "settings.goal"},
        {Kind::MissingBone, None, 5, "settings.rootBone"},
        {Kind::EmptyList, None, 5, "settings.goals"},
    };
    CHECK(HasExactly(scene.Issues(), expected));

    // 덜 된 솔버는 실행 사본에 남고 연결할 때 쉰다.
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(made->Solvers().Size() == 6);
    const auto binding = scene.BindTo(made, scene.body);
    REQUIRE(binding.Get() != nullptr);
    CHECK(binding->Solvers().IsEmpty() && binding->Issues().Size() == 6);
    for (usize index = 0; index < binding->Issues().Size(); ++index) {
        CHECK(binding->Issues()[index].isResting && binding->Issues()[index].solver == index);
    }
}

TEST(IkRigAsset_FindsWrongSolverValues) {
    RigScene scene;
    REQUIRE(scene.ready);
    const AllSolvers solvers(scene);
    REQUIRE(solvers.ready);
    const float bad = platform::PlatformMath::QuietNaN<float>();
    solvers.limb->settings.options.pullDistribution = bad;
    solvers.limb->settings.correctsTwist = true;
    solvers.limb->settings.endForwardAxis = IkAxis::None;
    solvers.stretch->settings.squashStrength = bad;
    solvers.stretch->settings.bones[0].squashDirection.y = bad;
    solvers.pole->settings.alpha = bad;
    solvers.body->settings.positionPositive.z = bad;
    solvers.body->settings.goals[0].influence = bad;
    solvers.placed->settings.goal = scene.Intern("nothing");
    solvers.placed->settings.rotationAlpha = bad;
    solvers.full->settings.maxAngle = bad;
    solvers.full->settings.goals[0].goal = scene.Intern("nothing");
    solvers.full->settings.goals[0].pinRotation = bad;
    solvers.full->settings.bones[0].bone = Name{};
    solvers.full->settings.bones[0].limitY.maximum = bad;
    const Expected expected[] = {
        {Kind::MissingAxis, None, 0, "settings.endForwardAxis"},
        {Kind::InvalidSetting, None, 0, "settings.options.pullDistribution"},
        {Kind::InvalidSetting, None, 1, "settings.squashStrength"},
        {Kind::InvalidSetting, None, 1, "settings.bones", 0, "squashDirection"},
        {Kind::InvalidSetting, None, 2, "settings.alpha"},
        {Kind::InvalidSetting, None, 3, "settings.positionPositive"},
        {Kind::InvalidSetting, None, 3, "settings.goals", 0, "influence"},
        {Kind::UnknownGoal, None, 4, "settings.goal"},
        {Kind::InvalidSetting, None, 4, "settings.rotationAlpha"},
        {Kind::InvalidSetting, None, 5, "settings.maxAngle"},
        {Kind::UnknownGoal, None, 5, "settings.goals", 0, "goal"},
        {Kind::InvalidSetting, None, 5, "settings.goals", 0, "pinRotation"},
        {Kind::MissingBone, None, 5, "settings.bones", 0, "bone"},
        {Kind::InvalidSetting, None, 5, "settings.bones", 0, "limitY.maximum"},
    };
    CHECK(HasExactly(scene.Issues(), expected));
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    REQUIRE(scene.Build().Get() != nullptr);
    CHECK(warnings.Count() == 14);
    CHECK(warnings.CountWith("no axis is set (solvers[0].settings.endForwardAxis)") == 1);
    CHECK(warnings.CountWith(
              "a value is not finite (solvers[5].settings.bones[0].limitY.maximum)") == 1);
    CHECK(warnings.CountWith(
              "the goal is not in the goal list (solvers[5].settings.goals[0].goal)") == 1);

    // 비틀림을 고치지 않으면 축이 없어도 된다.
    solvers.limb->settings.correctsTwist = false;
    CHECK(HasExactly(scene.Issues(), Span<const Expected>(expected).Mid(1)));

    // 꺼진 솔버는 검사하지 않는다.
    solvers.limb->isEnabled = false;
    solvers.stretch->isEnabled = false;
    CHECK(HasExactly(scene.Issues(), Span<const Expected>(expected).Mid(4)));
}

// 실수 칸마다 틀린 값을 넣는다. 검사는 그 칸을 짚고, 연결은 그 솔버나 항목만 쓰지 않는다.
TEST(IkRigAsset_FindsEveryWrongNumber) {
    RigScene scene;
    REQUIRE(scene.ready);
    const AllSolvers solvers(scene);
    REQUIRE(solvers.ready);
    LimbIkOptions& limb = solvers.limb->settings.options;
    StretchLimbIkSettings& stretch = solvers.stretch->settings;
    BodyMoverIkSettings& body = solvers.body->settings;
    SetTransformIkSettings& placed = solvers.placed->settings;
    FullBodyIkSettings& full = solvers.full->settings;
    FullBodyIkRootPrePull& pull = full.rootPrePull;
    FullBodyIkGoal& goal = full.goals[0];
    FullBodyIkBone& bone = full.bones[0];
    const StringView goals = "settings.goals";
    const StringView bones = "settings.bones";
    const ValueCase cases[] = {
        {&limb.reachPrecision, 0, "settings.options.reachPrecision"},
        {&limb.minRotationAngle, 0, "settings.options.minRotationAngle"},
        {&limb.pullDistribution, 0, "settings.options.pullDistribution"},
        {&limb.reachStepAlpha, 0, "settings.options.reachStepAlpha"},
        {&stretch.maxStretchDistance, 1, "settings.maxStretchDistance"},
        {&stretch.stretchStartPercent, 1, "settings.stretchStartPercent"},
        {&stretch.endRotationAlpha, 1, "settings.endRotationAlpha"},
        {&stretch.squashStrength, 1, "settings.squashStrength"},
        {&stretch.bones[0].squashDirection.x, 1, bones, "squashDirection"},
        {&solvers.pole->settings.alpha, 2, "settings.alpha"},
        {&body.positionAlpha, 3, "settings.positionAlpha"},
        {&body.positionPositive.x, 3, "settings.positionPositive"},
        {&body.positionNegative.y, 3, "settings.positionNegative"},
        {&body.rotationAlpha, 3, "settings.rotationAlpha"},
        {&body.rotationAxisAlpha.z, 3, "settings.rotationAxisAlpha"},
        {&body.goals[0].influence, 3, goals, "influence"},
        {&placed.positionAlpha, 4, "settings.positionAlpha"},
        {&placed.rotationAlpha, 4, "settings.rotationAlpha"},
        {&placed.alpha, 4, "settings.alpha"},
        {&full.massMultiplier, 5, "settings.massMultiplier"},
        {&pull.positionAlpha, 5, "settings.rootPrePull.positionAlpha"},
        {&pull.positionAxisAlpha.x, 5, "settings.rootPrePull.positionAxisAlpha"},
        {&pull.rotationAlpha, 5, "settings.rootPrePull.rotationAlpha"},
        {&pull.rotationAxisAlpha.z, 5, "settings.rootPrePull.rotationAxisAlpha"},
        {&full.pullChainAlpha, 5, "settings.pullChainAlpha"},
        {&full.maxAngle, 5, "settings.maxAngle"},
        {&full.overRelaxation, 5, "settings.overRelaxation"},
        {&goal.strengthAlpha, 5, goals, "strengthAlpha"},
        {&goal.pullChainAlpha, 5, goals, "pullChainAlpha"},
        {&goal.pinRotation, 5, goals, "pinRotation"},
        {&bone.rotationStiffness, 5, bones, "rotationStiffness"},
        {&bone.positionStiffness, 5, bones, "positionStiffness"},
        {&bone.limitX.minimum, 5, bones, "limitX.minimum"},
        {&bone.limitX.maximum, 5, bones, "limitX.maximum"},
        {&bone.limitY.minimum, 5, bones, "limitY.minimum"},
        {&bone.limitY.maximum, 5, bones, "limitY.maximum"},
        {&bone.limitZ.minimum, 5, bones, "limitZ.minimum"},
        {&bone.limitZ.maximum, 5, bones, "limitZ.maximum"},
        {&bone.preferredAngles.y, 5, bones, "preferredAngles"},
    };
    for (const ValueCase& wrong : cases) {
        const float right = *wrong.value;
        *wrong.value = platform::PlatformMath::Infinity<float>();
        const bool isItem = !wrong.itemField.IsEmpty();
        const Expected expected[] = {{Kind::InvalidSetting, None, wrong.solver, wrong.field,
                                      isItem ? 0 : None, wrong.itemField}};
        CHECK(HasExactly(scene.Issues(), expected));
        const auto made = scene.Build();
        REQUIRE(made.Get() != nullptr);
        const auto binding = scene.BindTo(made, scene.body);
        REQUIRE(binding.Get() != nullptr && binding->Issues().Size() == 1);
        CHECK(binding->Issues()[0].issue == IkBindIssue::InvalidSetting);
        CHECK(binding->Issues()[0].solver == wrong.solver);
        // 항목이 하나뿐인 목표 목록은 쓸 목표가 없어 쉰다. 본 설정은 그 설정만 빠진다.
        const bool isResting = wrong.field != bones;
        CHECK(binding->Issues()[0].isResting == isResting);
        CHECK(binding->Solvers().Size() == (isResting ? 5 : 6));
        *wrong.value = right;
    }

    CHECK(scene.Issues().IsEmpty());
}

TEST(IkRigAsset_SkipsEmptyAndDisabledSolvers) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.AddSolverHandle(ObjectHandle{});
    scene.FillTwoLimbs();
    REQUIRE(scene.ready);
    const Span<const ObjectHandle> solvers = scene.Rig().solvers.View();
    REQUIRE(solvers.Size() == 3);
    asset_test::Pointer<LimbIkSolverDefinition>(scene.registry, solvers[1])->isEnabled = false;
    const Expected expected[] = {{.kind = Kind::EmptySolver, .solver = 0}};
    CHECK(HasExactly(scene.Issues(), expected));
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(warnings.Count() == 1);
    CHECK(warnings.CountWith("the solver entry is empty (solvers[0])") == 1);
    REQUIRE(made->Solvers().Size() == 1);
    CHECK(made->Solvers()[0].index == 2);
    const auto binding = scene.BindTo(made, scene.body);
    REQUIRE(binding.Get() != nullptr);
    REQUIRE(binding->Solvers().Size() == 1);
    CHECK(binding->Solvers()[0].index == 2 && binding->Issues().IsEmpty());
}

// 모듈 밖에서 만든 솔버도 같은 길로 검사하고 만든다.
TEST(IkRigAsset_UsesSolversOfOtherModules) {
    RigScene scene;
    REQUIRE(scene.ready);
    auto* const lift = scene.AddSolver<TestLiftIkSolverDefinition>();
    REQUIRE(lift != nullptr);
    lift->height = platform::PlatformMath::QuietNaN<float>();
    const Expected expected[] = {{Kind::MissingBone, None, 0, "bone"},
                                 {Kind::InvalidSetting, None, 0, "height"}};
    CHECK(HasExactly(scene.Issues(), expected));
    lift->height = 4.0f;
    lift->bone = scene.Intern("Head");
    CHECK(scene.Issues().IsEmpty());
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    const auto binding = scene.BindTo(made, scene.body);
    REQUIRE(binding.Get() != nullptr);
    CHECK(binding->Solvers().Size() == 1 && binding->Issues().IsEmpty());

    // 만들지 못한 솔버만 빠지고 까닭을 알린다.
    auto* const second = scene.AddSolver<TestLiftIkSolverDefinition>();
    REQUIRE(second != nullptr);
    second->bone = lift->bone;
    const struct {
        TestIkCreation creation;
        StringView text;
    } wrongs[] = {{TestIkCreation::Fails, "can't be created: Unsupported (solvers[0])"},
                  {TestIkCreation::GivesNothing, "can't be created: NotFound (solvers[0])"}};
    for (const auto& wrong : wrongs) {
        lift->creation = wrong.creation;
        RigWarnings warnings;
        REQUIRE(warnings.ready);
        const auto rest = scene.Build();
        REQUIRE(rest.Get() != nullptr && rest->Solvers().Size() == 1);
        CHECK(rest->Solvers()[0].index == 1);
        CHECK(warnings.Count() == 1 && warnings.CountWith(wrong.text) == 1);
    }
}

// 실행 사본은 에셋이 바뀌거나 없어져도 그대로다.
TEST(IkRigAsset_KeepsTheTemplateWithoutTheAsset) {
    RigScene scene;
    REQUIRE(scene.ready);
    const AllSolvers solvers(scene);
    REQUIRE(solvers.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    solvers.full->settings.goals[0].goal = Name{};
    solvers.stretch->settings.bones.Clear();
    solvers.limb->settings.startBone = Name{};
    REQUIRE(scene.registry.Discard(scene.access, scene.package.Handle()));
    scene.package = RootRef<Object>();
    REQUIRE(scene.registry.Collect(scene.access));
    REQUIRE(asset_test::Pointer<IkRig>(scene.registry, scene.rig) == nullptr);
    CHECK(made->Goals().Size() == 2 && !made->AssetName().IsEmpty());
    const auto binding = scene.BindTo(made, scene.body);
    REQUIRE(binding.Get() != nullptr);
    CHECK(binding->Issues().IsEmpty() && binding->Solvers().Size() == 6);
}

TEST(IkRigAsset_RejectsOtherObjects) {
    RigScene scene;
    REQUIRE(scene.ready);
    Array<IkRigIssue> issues(scene.env.allocator);
    const auto* const limb = scene.AddSolver<LimbIkSolverDefinition>();
    REQUIRE(limb != nullptr);
    const ObjectHandle solver = scene.Rig().solvers.View()[0];
    for (const ObjectHandle wrong : {ObjectHandle{}, solver}) {
        CHECK(!ValidateIkRig(scene.registry, scene.access, wrong, issues));
        CHECK(!BuildIkRigTemplate(scene.registry, scene.access, wrong, scene.env.allocator));
    }

    CHECK(issues.IsEmpty());
}

TEST(IkRigAsset_ReportsMissingMemory) {
    RigScene scene;
    REQUIRE(scene.ready);
    const AllSolvers solvers(scene);
    REQUIRE(solvers.ready);
    scene.AddGoal("", "");
    solvers.limb->settings.goal = Name{};
    REQUIRE(scene.Rig().chains.TryPushBack({}));
    IkRigChain arm;
    arm.name = scene.Intern("arm");
    arm.startBone = arm.endBone = scene.Intern("RightHand");
    REQUIRE(scene.Rig().chains.TryPushBack(arm));
    const RigWarnings warnings;
    REQUIRE(warnings.ready);
    test::NFailAllocator failing(scene.env.allocator);
    const auto count = [&](auto&& run) noexcept {
        failing.DisableFailure();
        const uint64 before = failing.Attempts();
        CHECK(run() == ErrorCode::None);
        const uint64 attempts = failing.Attempts() - before;
        CHECK(attempts > 0);
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            CHECK(run() == ErrorCode::OutOfMemory);
        }

        failing.DisableFailure();
    };
    count([&]() noexcept {
        Array<IkRigIssue> issues(failing);
        auto checked = ValidateIkRig(scene.registry, scene.access, scene.rig, issues);
        return checked ? ErrorCode::None : checked.Error();
    });
    count([&]() noexcept {
        auto made = BuildIkRigTemplate(scene.registry, scene.access, scene.rig, failing);
        return made ? ErrorCode::None : made.Error();
    });
    // 솔버의 칸이 처음으로 적는 잘못일 때도 같다.
    RigScene unset;
    REQUIRE(unset.ready);
    REQUIRE(unset.AddSolver<LimbIkSolverDefinition>() != nullptr);
    count([&]() noexcept {
        Array<IkRigIssue> issues(failing);
        auto checked = ValidateIkRig(unset.registry, unset.access, unset.rig, issues);
        return checked ? ErrorCode::None : checked.Error();
    });
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    count([&]() noexcept {
        auto bound = BindIkRig(made, RigScene::InputOf(scene.body), failing);
        return bound ? ErrorCode::None : bound.Error();
    });
}

// 저장하고 다시 읽어도 설정이 모두 같다.
TEST(IkRigAsset_KeepsValuesThroughSaving) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        RigScene scene(kind);
        REQUIRE(scene.ready);
        const AllSolvers solvers(scene);
        REQUIRE(solvers.ready);
        solvers.limb->settings.correctsTwist = true;
        solvers.limb->settings.endForwardAxis = IkAxis::Z;
        solvers.stretch->settings.squashMode = StretchLimbSquashMode::Bulge;
        solvers.stretch->settings.bones[0].squashDirection = Vec3(0.0f, 1.0f, 0.5f);
        solvers.pole->settings.alpha = 0.5f;
        solvers.body->settings.goals[0].influence = 0.75f;
        solvers.placed->settings.movesChildren = false;
        solvers.placed->isEnabled = false;
        solvers.full->settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
        solvers.full->settings.goals[0].chainDepth = 3;
        solvers.full->settings.bones[0].limitX.mode = FullBodyIkLimitMode::Limited;
        solvers.full->settings.bones[0].preferredAngles = Vec3(1.0f, 2.0f, 3.0f);
        IkRigChain arm;
        arm.name = scene.Intern("arm");
        arm.startBone = scene.Intern("RightUpperArm");
        arm.endBone = scene.Intern("RightHand");
        arm.goal = scene.Intern("hand");
        REQUIRE(scene.Rig().chains.TryPushBack(arm));
        scene.Rig().pelvisBone = scene.Intern("Pelvis");
        scene.Rig().rootBone = scene.Intern("Root");
        const PackageWriteOptions options =
            kind == PackageKind::Editor ? asset_test::EditorOptions() : asset_test::CookedOptions();
        Array<uint8> files[1] = {asset_test::Write(scene.env.allocator, scene.registry,
                                                   scene.package.Handle(), options)};
        REQUIRE(!files[0].IsEmpty());
        ObjectRegistry& target = *scene.env.target;
        RootRef<Object> roots[1];
        ObjectHandle handles[1];
        REQUIRE(asset_test::LoadAll(scene.env, target, files, kind, nullptr, roots, handles));
        auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        const IkRig* const loaded = asset_test::Pointer<IkRig>(target, found.Value());
        REQUIRE(loaded != nullptr && loaded->solvers.View().Size() == 6);
        CHECK(detail::ValueSame<Array<IkRigGoal>>::Same(loaded->goals, scene.Rig().goals));
        CHECK(
            detail::ValueSame<Array<Name>>::Same(loaded->excludedBones, scene.Rig().excludedBones));
        CHECK(detail::ValueSame<Array<IkRigChain>>::Same(loaded->chains, scene.Rig().chains));
        CHECK(loaded->chains.Size() == 1);
        CHECK(loaded->pelvisBone == scene.Rig().pelvisBone);
        CHECK(loaded->rootBone == scene.Rig().rootBone);
        const auto same = [&](usize index, const auto& original) noexcept {
            using Definition = RemoveCvRefT<decltype(original)>;
            const auto* const read =
                asset_test::Pointer<Definition>(target, loaded->solvers.View()[index]);
            return read != nullptr && read->isEnabled == original.isEnabled &&
                   detail::ValueSame<decltype(original.settings)>::Same(read->settings,
                                                                        original.settings);
        };
        CHECK(same(0, *solvers.limb) && same(1, *solvers.stretch) && same(2, *solvers.pole));
        CHECK(same(3, *solvers.body) && same(4, *solvers.placed) && same(5, *solvers.full));
        solvers.full->settings.goals[0].chainDepth = 4;
        CHECK(!same(5, *solvers.full));
    }
}

} // namespace rocks
