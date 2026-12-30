#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/BlendToSourceGoalStep.h"
#include "../Private/ChainGoalStep.h"
#include "../Private/FloorGoalStep.h"
#include "../Private/OffsetGoalStep.h"
#include "../Private/ScaleGoalStep.h"
#include "../Private/SpeedPlantGoalStep.h"
#include "../Private/StrideWarpGoalStep.h"
#include "../Private/WeaponGoalStep.h"
#include "RetargetGoalProbe.h"
#include "RetargetIkScene.h"
#include "RetargetUeGoals.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/LimbIkSettings.h>
#include <IkRig/Private/LimbIkSolver.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <PoseRetarget/RetargetCurve.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 목표 step마다의 설정과, 모든 목표 step이 함께 지키는 것이다(Docs/Design/PoseRetarget 4.1절,
// 4.2절). 식은 RetargetUeGoalTests가 본다.
namespace rocks::retarget_goal_step_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr double Frame = 1.0 / 60.0;

// 모든 목표 step을 넣은 장면이다. 모두 손과 발의 목표를 눈에 띄게 옮긴다.
class EveryStepScene : public IkScene {
public:
    explicit EveryStepScene(uint64 seed) noexcept : IkScene(seed) {
        const int32 gun = static_cast<int32>(target.Add("gun", 0, Vec3(20, 30, 90)));
        (void)target.Add("grip_l", gun, Vec3(5, -20, 3));
        (void)target.Add("grip_r", gun, Vec3(-2, 1, 4));
        (void)target.Add("digit_l", static_cast<int32>(target.Find("toe_l")), Vec3(2, 0, 0));
        AddLimbGoals();
        AddChainStep();
        AddPlainSteps();
        AddWeaponStep();
        AddGroundSteps();
    }

private:
    void AddChainStep() noexcept {
        ChainGoalStepSettings settings(allocator);
        for (const Limb& limb : Limbs) {
            ChainGoalSettings chain;
            chain.chain = Intern(limb.chain);
            chain.offset = Vec3(3, 0, 0);
            ready = ready && settings.chains.TryPushBack(chain).IsOk();
        }

        AddGoalStep(ChainGoalStep::Make(settings, allocator));
    }

    void AddPlainSteps() noexcept {
        BlendToSourceGoalStepSettings blend(allocator);
        OffsetGoalStepSettings offset(allocator);
        ScaleGoalStepSettings scale(allocator);
        for (const Limb& limb : Limbs) {
            BlendToSourceGoalSettings toSource;
            toSource.chain = Intern(limb.chain);
            toSource.blendToSource = 0.5f;
            OffsetGoalSettings moved;
            moved.chain = toSource.chain;
            moved.globalOffset = Vec3(1, 2, 3);
            ScaleGoalSettings scaled;
            scaled.chain = toSource.chain;
            scaled.scaleAlongChain = 0.9f;
            ready = ready && blend.chains.TryPushBack(toSource).IsOk() &&
                    offset.chains.TryPushBack(moved).IsOk() &&
                    scale.chains.TryPushBack(scaled).IsOk();
        }

        AddGoalStep(BlendToSourceGoalStep::Make(blend, allocator));
        AddGoalStep(OffsetGoalStep::Make(offset, allocator));
        AddGoalStep(ScaleGoalStep::Make(scale, allocator));
    }

    void AddWeaponStep() noexcept {
        WeaponGoalStepSettings weapon;
        weapon.leftHandBone = Intern("hand_l");
        weapon.rightHandBone = Intern("hand_r");
        weapon.ikHandGunBone = Intern("gun");
        weapon.leftIkHandBone = Intern("grip_l");
        weapon.rightIkHandBone = Intern("grip_r");
        weapon.weaponScale = 1.5f;
        AddGoalStep(WeaponGoalStep(weapon, allocator).CloneUnbound(allocator));
    }

    void AddGroundSteps() noexcept {
        StrideWarpGoalStepSettings stride(allocator);
        SpeedPlantGoalStepSettings plant(allocator);
        FloorGoalStepSettings floor(allocator);
        stride.forwardAxis = RetargetForwardAxis::PositiveX;
        stride.sidewaysOffset = 5.0f;
        floor.forwardAxis = RetargetForwardAxis::PositiveX;
        for (const StringView side : {"leg_l", "leg_r"}) {
            StrideWarpGoalSettings warped;
            warped.chain = Intern(side);
            SpeedPlantGoalSettings planted;
            planted.chain = warped.chain;
            planted.speedCurve = Intern(side);
            FloorGoalSettings foot;
            foot.chain = warped.chain;
            foot.isEnabled = true;
            foot.usesFoot = true;
            ready = ready && stride.chains.TryPushBack(warped).IsOk() &&
                    plant.chains.TryPushBack(planted).IsOk() &&
                    floor.chains.TryPushBack(foot).IsOk();
        }

        FloorToeSettings toe;
        toe.chain = Intern("leg_l");
        toe.bone = Intern("digit_l");
        toe.vertical = -60.0f;
        ready = ready && floor.toes.TryPushBack(toe).IsOk();
        AddGoalStep(StrideWarpGoalStep::Make(stride, allocator));
        AddGoalStep(SpeedPlantGoalStep::Make(plant, allocator));
        AddGoalStep(FloorGoalStep::Make(floor, allocator));
    }
};

// 원본의 손과 발을 움직이고 커브를 채운 입력이다. component와 curves는 입력보다 오래 살아야 한다.
RetargetInput MovingInput(Span<const Transform3f> component,
                          Span<const RetargetCurve> curves) noexcept {
    RetargetInput input;
    input.source = component;
    input.deltaSeconds = Frame;
    input.curves = curves;
    input.componentMotion.translation = Vec3d(-1, 0, 0);
    return input;
}

// 설정 하나로 arm_l의 목표를 고친 결과다.
template <class Step, class Settings, class Chain>
UeGoal GoalWith(const Settings& settings, const Chain& chain, UeGoal& plain) noexcept {
    IkScene scene(801);
    scene.AddLimbGoals();
    Settings copy(scene.allocator);
    copy.alpha = settings.alpha;
    Chain named = chain;
    named.chain = scene.Intern("arm_l");
    scene.ready = scene.ready && copy.chains.TryPushBack(named).IsOk();
    scene.AddGoalStep(Step::Make(copy, scene.allocator));
    const bool isBound = scene.BindWithIk();
    CHECK(isBound);
    if (!isBound) {
        return {};
    }

    CHECK(scene.binding->Issues().IsEmpty());
    scene.PoseSource();
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    plain = MakeChainGoalLikeUe(UeGoalInput(scene, Limbs[0]), {});
    const Transform3d& hand = scene.result[scene.target.Find("hand_l")];
    return {hand.translation, hand.rotation};
}

// ChainGoalStepSettings에는 alpha가 없다.
bool BindsChainGoal(const ChainGoalSettings& chain, Vec3d& hand) noexcept {
    IkScene scene(802);
    scene.AddLimbGoals();
    ChainGoalStepSettings settings(scene.allocator);
    ChainGoalSettings named = chain;
    named.chain = scene.Intern("arm_l");
    scene.ready = scene.ready && settings.chains.TryPushBack(named).IsOk();
    scene.AddGoalStep(ChainGoalStep::Make(settings, scene.allocator));
    const bool isBound = scene.BindWithIk();
    CHECK(isBound);
    if (!isBound) {
        return false;
    }

    const uint32 reported = scene.CountIssues(Issue::InvalidSetting, "arm_l");
    CHECK(scene.binding->Issues().Size() == reported);
    scene.PoseSource();
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    hand = scene.result[scene.target.Find("hand_l")].translation;
    return reported == 0;
}

} // namespace

// 꺼진 목표에는 본의 자리가 남아 있다. 어느 step도 바꾸지 않는다.
TEST(RetargetGoalStep_LeavesDisabledGoalsAlone) {
    EveryStepScene scene(800);
    GoalProbeLog probe;
    Array<RetargetGoal> goals(scene.allocator);
    REQUIRE(goals.TryResize(4));
    probe.goals = &goals;
    scene.AddGoalStep(GoalProbe::Make(probe, scene.allocator));
    for (const Limb& limb : Limbs) {
        RetargetIkChainSettings off;
        off.chain = scene.Intern(limb.chain);
        off.isEnabled = false;
        REQUIRE(scene.chainSettings.TryPushBack(off));
    }

    REQUIRE(scene.BindWithIk());
    CHECK(scene.binding->Issues().IsEmpty());
    const RetargetCurve curves[] = {{scene.Intern("leg_l"), 1.0f}, {scene.Intern("leg_r"), 90.0f}};
    for (uint32 frame = 0; frame < 3; ++frame) {
        scene.PoseSource();
        const Array<Transform3f> component = scene.source.PoseComponent();
        CHECK(scene.Run(MovingInput(component.View(), curves)).rejectedStep ==
              RetargetResult::None);
        CHECK(scene.reach.enabledGoals == 0);
        for (usize index = 0; index < 4; ++index) {
            const Transform3d& bone = scene.before[scene.target.Find(Limbs[index].end)];
            CHECK(!goals[index].isEnabled);
            CHECK(ik_test::NearPoint(bone.translation, goals[index].position, 1.0e-6));
            CHECK(ik_test::NearRotation(bone.rotation, goals[index].rotation, 1.0e-3));
        }
    }

    CHECK(probe.runs == 3);
}

// 옮기는 칸 하나만 적어도 step이 돈다.
TEST(RetargetGoalStep_OffsetsWithEachSetting) {
    RandomStream random(803);
    for (uint32 field = 0; field < 4; ++field) {
        OffsetGoalSettings chain;
        const Vec3 moved = Vec3(ik_test::RandomVector(random, 10.0));
        const Quatd turned = ik_test::RandomRotation(random);
        switch (field) {
        case 0:
            chain.globalOffset = moved;
            break;
        case 1:
            chain.localOffset = moved;
            break;
        case 2:
            chain.globalRotationOffset = turned;
            break;
        default:
            chain.localRotationOffset = turned;
            break;
        }

        SystemAllocator allocator;
        const OffsetGoalStepSettings whole(allocator);
        UeGoal goal;
        const UeGoal got = GoalWith<OffsetGoalStep>(whole, chain, goal);
        const UeGoal plain = goal;
        OffsetGoalLikeUe(whole, chain, goal);
        CHECK(ik_test::NearPoint(goal.position, got.position, 1.0e-3));
        CHECK(ik_test::NearRotation(goal.rotation, got.rotation, 1.0e-4));
        CHECK(Distance(goal.position, plain.position) > 0.1 ||
              AngularDistance(goal.rotation, plain.rotation) > 0.01);
    }
}

// 크기 하나만 적어도 step이 돌고, 음수는 0으로 본다.
TEST(RetargetGoalStep_ScalesWithEachSetting) {
    float ScaleGoalSettings::* const fields[] = {&ScaleGoalSettings::scaleVertical,
                                                 &ScaleGoalSettings::scaleHorizontal,
                                                 &ScaleGoalSettings::scaleAlongChain};
    SystemAllocator allocator;
    const ScaleGoalStepSettings whole(allocator);
    for (float ScaleGoalSettings::* const field : fields) {
        UeGoal plain;
        ScaleGoalSettings chain;
        chain.*field = 0.5f;
        const UeGoal half = GoalWith<ScaleGoalStep>(whole, chain, plain);
        chain.*field = 0.0f;
        const UeGoal none = GoalWith<ScaleGoalStep>(whole, chain, plain);
        chain.*field = -2.0f;
        const UeGoal negative = GoalWith<ScaleGoalStep>(whole, chain, plain);
        CHECK(Distance(half.position, plain.position) > 0.1);
        CHECK(ik_test::NearPoint(Lerp(none.position, plain.position, 0.5), half.position, 1.0e-3));
        CHECK(ik_test::NearPoint(none.position, negative.position, 1.0e-9));
    }
}

// 사슬에서 다시 만드는 목표의 칸이다. 범위를 벗어나면 끝으로 맞춘다.
TEST(RetargetGoalStep_LimitsTheChainGoal) {
    const auto handWith = [](const ChainGoalSettings& settings) noexcept {
        Vec3d hand;
        CHECK(BindsChainGoal(settings, hand));
        return hand;
    };
    const auto same = [&](const ChainGoalSettings& outside,
                          const ChainGoalSettings& limit) noexcept {
        CHECK(ik_test::NearPoint(handWith(outside), handWith(limit), 1.0e-9));
        CHECK(Distance(handWith(limit), handWith({})) > 0.1);
    };

    ChainGoalSettings outside;
    ChainGoalSettings limit;
    outside.scaleVertical = -1.0f;
    limit.scaleVertical = 0.0f;
    same(outside, limit);
    // 세로 크기에는 위 끝이 없다.
    outside.scaleVertical = 9.0f;
    limit.scaleVertical = 5.0f;
    CHECK(Distance(handWith(outside), handWith(limit)) > 0.1);

    outside = {};
    limit = {};
    outside.extension = -1.0f;
    limit.extension = 0.0f;
    same(outside, limit);
    outside.extension = 9.0f;
    limit.extension = 5.0f;
    same(outside, limit);

    outside = {};
    limit = {};
    outside.blendToSource = 7.0f;
    outside.blendToSourceWeights = Vec3(-2.0f, 3.0f, 1.0f);
    limit.blendToSource = 1.0f;
    limit.blendToSourceWeights = Vec3(0, 1, 1);
    same(outside, limit);
}

// 유한하지 않은 칸이 하나라도 있으면 그 사슬의 설정을 쓰지 않고 알린다.
TEST(RetargetGoalStep_ChecksEveryChainGoalValue) {
    float ChainGoalSettings::* const numbers[] = {
        &ChainGoalSettings::blendToSource, &ChainGoalSettings::blendToSourceTranslation,
        &ChainGoalSettings::blendToSourceRotation, &ChainGoalSettings::scaleVertical,
        &ChainGoalSettings::extension};
    Vec3 ChainGoalSettings::* const vectors[] = {&ChainGoalSettings::blendToSourceWeights,
                                                 &ChainGoalSettings::offset,
                                                 &ChainGoalSettings::localOffset};
    Vec3d hand;
    CHECK(BindsChainGoal({}, hand));
    for (float ChainGoalSettings::* const number : numbers) {
        ChainGoalSettings settings;
        settings.*number = NotANumber;
        CHECK(!BindsChainGoal(settings, hand));
    }

    for (Vec3 ChainGoalSettings::* const vector : vectors) {
        for (float Vec3::* const axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
            ChainGoalSettings settings;
            settings.*vector.*axis = NotANumber;
            CHECK(!BindsChainGoal(settings, hand));
        }
    }

    ChainGoalSettings turned;
    turned.rotationOffset = Quatd(0, 0, 0, 0);
    CHECK(!BindsChainGoal(turned, hand));
}

// 모든 step을 넣어도 연결과 실행기를 만들 때의 메모리 부족을 알린다.
TEST(RetargetGoalStep_FailsWithoutMemory) {
    EveryStepScene scene(804);
    REQUIRE(scene.BindWithIk());
    const RetargetBindInput input{scene.source.Input(), scene.target.Input()};
    const auto make = [&](Allocator& allocator) noexcept {
        auto binding = BindRetarget(scene.retarget, input, allocator);
        if (!binding) {
            return binding.Error();
        }

        RetargetRunner runner(allocator);
        auto bound = runner.Bind(Move(binding.Value()));
        return bound ? ErrorCode::None : bound.Error();
    };
    test::NFailAllocator counted(scene.allocator);
    CHECK(make(counted) == ErrorCode::None);
    const uint64 attempts = counted.Attempts();
    CHECK(attempts > 80);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        test::NFailAllocator limited(scene.allocator);
        limited.FailOnAttempt(attempt);
        CHECK(make(limited) == ErrorCode::OutOfMemory);
    }
}

TEST(RetargetGoalStep_RunsWithoutAllocating) {
    EveryStepScene scene(805);
    REQUIRE(scene.BindWithIk());
    test::NFailAllocator counted(scene.allocator);
    auto binding =
        BindRetarget(scene.retarget, {scene.source.Input(), scene.target.Input()}, counted);
    REQUIRE(binding);
    RetargetRunner runner(counted);
    REQUIRE(runner.Bind(Move(binding.Value())));
    const uint64 attempts = counted.Attempts();
    CHECK(attempts > 0);
    const Name left = scene.Intern("leg_l");
    for (uint32 frame = 0; frame < 20; ++frame) {
        scene.PoseSource();
        const RetargetCurve curve{left, frame / 5 % 2 == 0 ? 1.0f : 90.0f};
        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input = MovingInput(component.View(), {&curve, 1});
        input.isIkEnabled = frame % 7 != 6;
        CHECK(runner.Run(input, scene.local.View()).rejectedStep == RetargetResult::None);
        CHECK(scene.reach.enabledGoals == 4);
    }

    runner.Forget();
    CHECK(counted.Attempts() == attempts);
}

// 연결 하나를 두 스레드의 캐릭터가 함께 쓴다. 솔버와 목표 step의 기억은 캐릭터마다 따로다.
TEST(RetargetGoalStep_SharesTheBindingBetweenThreads) {
    constexpr uint32 ThreadCount = 2;
    constexpr uint32 FrameCount = 60;
    EveryStepScene scene(806);
    for (const Limb& limb : Limbs) {
        LimbIkSettings settings;
        settings.startBone = scene.Intern(limb.start);
        settings.endBone = scene.Intern(limb.end);
        for (const IkRigChain& chain : scene.Rig(RetargetSide::Target).chains) {
            if (chain.name == scene.Intern(limb.chain)) {
                settings.goal = chain.goal;
            }
        }

        auto solver = UniquePtr<LimbIkSolver>::TryMake(scene.allocator, settings, scene.allocator);
        REQUIRE(solver);
        REQUIRE(scene.solvers.TryPushBack(IkRigTemplate::Solver{
            static_cast<uint32>(scene.solvers.Size()), Move(solver.Value())}));
    }

    // 보는 step은 한곳에 적으므로 넣지 않는다.
    scene.AddStep(scene.MakeIkStep());
    REQUIRE(scene.Bind());
    CHECK(scene.binding->Issues().IsEmpty());

    struct Character {
        explicit Character(Allocator& allocator) noexcept
            : runner(allocator), component(allocator), local(allocator), poses(allocator) {
        }

        void Run() noexcept {
            for (uint32 frame = 0; frame < FrameCount && isGood; ++frame) {
                for (Transform3f& bone : component) {
                    bone.translation += step;
                }

                RetargetCurve curves[] = {{left, frame / 10 % 2 == 0 ? 1.0f : 90.0f},
                                          {right, frame / 10 % 2 == 0 ? 90.0f : 1.0f}};
                isGood =
                    runner.Run(MovingInput(component.View(), curves), local.View()).rejectedStep ==
                        RetargetResult::None &&
                    poses.TryAppend(local.View()).IsOk();
            }
        }

        static void Entry(void* context) noexcept {
            static_cast<Character*>(context)->Run();
        }

        RetargetRunner runner;
        Array<Transform3f> component;
        Array<Transform3f> local;
        // 프레임마다의 결과다.
        Array<Transform3f> poses;
        Vec3 step;
        Name left;
        Name right;
        bool isGood = true;
    };

    const auto same = [](const Character& a, const Character& b) noexcept {
        if (a.poses.Size() != b.poses.Size()) {
            return false;
        }

        for (usize index = 0; index < a.poses.Size(); ++index) {
            if (a.poses[index].translation != b.poses[index].translation ||
                a.poses[index].rotation != b.poses[index].rotation) {
                return false;
            }
        }

        return true;
    };

    Character together[ThreadCount] = {Character(scene.allocator), Character(scene.allocator)};
    Character alone[ThreadCount] = {Character(scene.allocator), Character(scene.allocator)};
    for (uint32 index = 0; index < ThreadCount; ++index) {
        PoseBody(scene.source, scene.random, 0.4, 5.0);
        const Array<Transform3f> component = scene.source.PoseComponent();
        for (Character* const character : {&together[index], &alone[index]}) {
            REQUIRE(character->runner.Bind(scene.binding));
            REQUIRE(character->component.TryAppend(component.View()));
            REQUIRE(character->local.TryResize(scene.target.Count()));
            character->step = Vec3(index == 0 ? 0.5f : -0.7f, 0, 0);
            character->left = scene.Intern("leg_l");
            character->right = scene.Intern("leg_r");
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
        CHECK(together[index].poses.Size() == FrameCount * scene.target.Count());
        CHECK(same(together[index], alone[index]));
    }

    CHECK(!same(together[0], together[1]));
}

} // namespace rocks::retarget_goal_step_tests_file
