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
};

bool HasExactly(const Array<IkRigIssue>& found, Span<const Expected> expected) noexcept {
    if (found.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < found.Size(); ++index) {
        const IkRigIssue& issue = found[index];
        const Expected& wanted = expected[index];
        if (issue.kind != wanted.kind || issue.goal != wanted.goal ||
            issue.solver != wanted.solver || StringView(issue.field) != wanted.field ||
            issue.item != wanted.item) {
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
        {.kind = Kind::EmptyGoalBone, .goal = 5}, {.kind = Kind::EmptyExcludedBone, .item = 1}};
    CHECK(HasExactly(scene.Issues(), expected));

    // 틀린 목표만 빠진다. 이름이 겹치면 앞의 것이 남는다.
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(warnings.Count() == 6);
    CHECK(warnings.CountWith("an earlier goal has the same name (goals[2])") == 1);
    CHECK(warnings.CountWith("the excluded bone has no name (excludedBones[1])") == 1);
    REQUIRE(made->Goals().Size() == 2);
    CHECK(made->Goals()[0].bone == scene.Intern("RightHand"));
    CHECK(made->FindGoal(scene.Intern("hand")) == 0);
    CHECK(made->FindGoal(scene.Intern("foot")) == 1);
    CHECK(made->FindGoal(scene.Intern("head")) == -1 && made->FindGoal(Name{}) == -1);
    CHECK(made->ExcludedBones().Size() == 1);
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
        {Kind::InvalidSetting, None, 0, "settings"},
        {Kind::InvalidSetting, None, 1, "settings"},
        {Kind::InvalidSetting, None, 1, "settings.bones", 0},
        {Kind::InvalidSetting, None, 2, "settings"},
        {Kind::InvalidSetting, None, 3, "settings"},
        {Kind::InvalidSetting, None, 3, "settings.goals", 0},
        {Kind::UnknownGoal, None, 4, "settings.goal"},
        {Kind::InvalidSetting, None, 4, "settings"},
        {Kind::InvalidSetting, None, 5, "settings"},
        {Kind::UnknownGoal, None, 5, "settings.goals", 0},
        {Kind::InvalidSetting, None, 5, "settings.goals", 0},
        {Kind::MissingBone, None, 5, "settings.bones", 0},
        {Kind::InvalidSetting, None, 5, "settings.bones", 0},
    };
    CHECK(HasExactly(scene.Issues(), expected));
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    REQUIRE(scene.Build().Get() != nullptr);
    CHECK(warnings.Count() == 13);
    CHECK(warnings.CountWith("a value is not finite (solvers[0].settings)") == 1);
    CHECK(warnings.CountWith("the goal is not in the goal list (solvers[5].settings.goals[0])") ==
          1);

    // 꺼진 솔버는 검사하지 않는다.
    solvers.limb->isEnabled = false;
    solvers.stretch->isEnabled = false;
    CHECK(HasExactly(scene.Issues(), Span<const Expected>(expected).Mid(3)));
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
