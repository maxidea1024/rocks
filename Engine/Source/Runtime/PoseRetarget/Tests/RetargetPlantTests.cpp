#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/PlantedGoal.h"
#include "../Private/SpeedPlantGoalStep.h"
#include "RetargetIkScene.h"
#include "RetargetUeGoals.h"
#include "RetargetUeGround.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <PoseRetarget/RetargetCurve.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 발 고정이다(Docs/Design/PoseRetarget 2.8절, 4.2절).
namespace rocks::retarget_plant_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr double Frame = 1.0 / 60.0;
constexpr double Still = 2.0;
constexpr double Moving = 200.0;

// step이 목표를 놓는 자리다.
Vec3d Blended(const PlantedGoal& memory, const Vec3d& goal) noexcept {
    return memory.IsStarted() ? Lerp(goal, memory.Position(), memory.Weight()) : goal;
}

// 왼발만 고정하는 장면이다. 커브 이름은 speed_l이다.
struct PlantScene : IkScene {
    explicit PlantScene(uint64 seed) noexcept : IkScene(seed), settings(allocator) {
        AddLimbGoals();
        SpeedPlantGoalSettings foot;
        foot.chain = Intern("leg_l");
        foot.speedCurve = Intern("speed_l");
        ready = ready && settings.chains.TryPushBack(foot).IsOk();
        curve = {foot.speedCurve, static_cast<float>(Moving)};
    }

    bool BindPlant(int32 lodLimit = EveryRetargetLod) noexcept {
        AddGoalStep(SpeedPlantGoalStep::Make(settings, allocator), lodLimit);
        return BindWithIk();
    }

    RetargetResult Step(double speed, double deltaSeconds = Frame,
                        const Transform3d& motion = Transform3d::Identity()) noexcept {
        const Array<Transform3f> component = source.PoseComponent();
        curve.value = static_cast<float>(speed);
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = deltaSeconds;
        input.curves = {&curve, 1};
        input.componentMotion = motion;
        input.lod = lod;
        input.isIkEnabled = isIkEnabled;
        return IkScene::Run(input);
    }

    Vec3d Foot() noexcept {
        return result[target.Find("toe_l")].translation;
    }

    // 고정하지 않았을 때의 목표다.
    Vec3d PlainGoal() noexcept {
        const UeGoalInput input(*this, Limbs[2]);
        return MakeChainGoalLikeUe(input, {}).position;
    }

    SpeedPlantGoalStepSettings settings;
    RetargetCurve curve;
    uint32 lod = 0;
    bool isIkEnabled = true;
};

} // namespace

TEST(RetargetPlant_MatchesUe) {
    IkScene scene(600);
    RandomStream& random = scene.random;
    for (uint64 round = 0; round < 60; ++round) {
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod =
            round % 2 == 0 ? PlantBlendMethod::Spring : PlantBlendMethod::MoveTowards;
        settings.speedThreshold = static_cast<float>(5.0 + 20.0 * random.NextDouble01());
        settings.springStrength = static_cast<float>(0.5 + 6.0 * random.NextDouble01());
        settings.maxBlendSpeed = static_cast<float>(100.0 + 900.0 * random.NextDouble01());
        settings.timeToMaxSpeedMs = static_cast<float>(20.0 + 400.0 * random.NextDouble01());
        settings.arrivalSpeedGain = static_cast<float>(1.0 + 19.0 * random.NextDouble01());
        PlantedGoal memory;
        UePlantState ue;
        Vec3d goal = ik_test::RandomVector(random, 50.0);
        Vec3d velocity = Vec3d::Zero();
        double speed = Moving;
        for (uint32 frame = 0; frame < 200; ++frame) {
            // 스무 프레임쯤마다 딛거나 뗀다.
            if (random.NextDouble01() < 0.05) {
                speed = speed == Moving ? Still : Moving;
                velocity = ik_test::RandomVector(random, speed);
            }

            const double delta = Frame * (0.5 + random.NextDouble01());
            goal += velocity * delta;
            memory.Advance(settings, goal, speed, delta);
            CHECK(memory.IsStarted());
            CHECK(memory.Weight() == 1.0);
            const Vec3d expected = ue.Update(goal, speed, delta, 1.0, settings);
            CHECK(ik_test::NearPoint(expected, memory.Position(), 1.0e-6));
        }
    }
}

// MoveTowards는 고정한 동안 그 자리에 있고, 뗀 뒤에는 목표를 따라잡아 붙는다.
TEST(RetargetPlant_CatchesUpAfterLifting) {
    IkScene scene(601);
    SpeedPlantGoalStepSettings settings(scene.allocator);
    settings.blendMethod = PlantBlendMethod::MoveTowards;
    PlantedGoal memory;
    Vec3d goal = Vec3d::Zero();
    memory.Advance(settings, goal, Still, Frame);
    for (uint32 frame = 0; frame < 30; ++frame) {
        goal += Vec3d(1, 0, 0);
        memory.Advance(settings, goal, Still, Frame);
        CHECK(memory.Position() == Vec3d::Zero());
    }

    double last = Distance(memory.Position(), goal);
    CHECK(last == 30.0);
    uint32 frames = 0;
    while (memory.Position() != goal && frames < 200) {
        goal += Vec3d(0, 1, 0);
        memory.Advance(settings, goal, Moving, Frame);
        const double distance = Distance(memory.Position(), goal);
        CHECK(distance <= last);
        last = distance;
        ++frames;
    }

    CHECK(frames > 5);
    CHECK(frames < 60);
    // 다시 디디면 지금 목표에 고정한다.
    const Vec3d planted = goal + Vec3d(0, 0, 1);
    memory.Advance(settings, planted, Still, Frame);
    memory.Advance(settings, planted + Vec3d(5, 5, 5), Still, Frame);
    CHECK(memory.Position() == planted);
}

// 따라잡기 전에 다시 디뎌도 고정한 자리까지 간다. 느리게 움직이는 목표에 끌려가지 않는다.
TEST(RetargetPlant_ReachesThePlantWhileTheGoalDrifts) {
    IkScene scene(602);
    SpeedPlantGoalStepSettings settings(scene.allocator);
    settings.blendMethod = PlantBlendMethod::MoveTowards;
    PlantedGoal memory;
    memory.Advance(settings, Vec3d::Zero(), Still, Frame);
    memory.Advance(settings, Vec3d(20, 0, 0), Moving, Frame);
    const Vec3d plant(20, 0, 0);
    Vec3d goal = plant;
    for (uint32 frame = 0; frame < 120; ++frame) {
        memory.Advance(settings, goal, 10.0, Frame);
        goal += Vec3d(10.0 * Frame, 0, 0);
    }

    CHECK(memory.Position() == plant);
}

// 커브가 사라지면 발을 놓고 효과를 줄여 없앤다. 돌아오면 튀지 않고 되돌린다.
TEST(RetargetPlant_LetsGoWithoutTheCurve) {
    for (const PlantBlendMethod method :
         {PlantBlendMethod::Spring, PlantBlendMethod::MoveTowards}) {
        IkScene scene(603);
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = method;
        PlantedGoal memory;
        const Vec3d plant(3, 4, 5);
        const Vec3d goal(43, 4, 5);
        // 커브가 없으면 시작하지 않는다. 음수도 없는 것이다.
        memory.Advance(settings, goal, {}, Frame);
        CHECK(!memory.IsStarted());
        memory.Advance(settings, goal, -1.0, Frame);
        CHECK(!memory.IsStarted());
        for (uint32 frame = 0; frame < 10; ++frame) {
            memory.Advance(settings, frame == 0 ? plant : goal, Still, Frame);
        }

        CHECK(ik_test::NearPoint(plant, Blended(memory, goal), 1.0e-9));
        Vec3d last = Blended(memory, goal);
        // 음수와 없는 것이 섞여도 같다.
        for (uint32 frame = 0; frame < 6; ++frame) {
            memory.Advance(settings, goal,
                           frame % 2 == 0 ? Optional<double>(-1.0) : Optional<double>(), Frame);
            const Vec3d now = Blended(memory, goal);
            CHECK(now.x > last.x);
            CHECK(now.x - last.x < 15.0);
            last = now;
        }

        CHECK(math::Abs(memory.Weight() - 0.5) < 1.0e-9);
        // 돌아오면 세기를 되돌린다. 자리는 이어진다.
        PlantedGoal back = memory;
        for (uint32 frame = 0; frame < 6; ++frame) {
            back.Advance(settings, goal, Moving, Frame);
        }

        CHECK(math::Abs(back.Weight() - 1.0) < 1.0e-9);
        for (uint32 frame = 0; frame < 7; ++frame) {
            memory.Advance(settings, goal, {}, Frame);
        }

        CHECK(!memory.IsStarted());
        CHECK(Blended(memory, goal) == goal);
        // 새로 시작하면 지금 목표에서 시작한다.
        memory.Advance(settings, goal, Moving, Frame);
        CHECK(ik_test::NearPoint(goal, memory.Position(), 1.0e-9));
    }
}

// 메시가 움직이면 기억한 자리와 속도가 모두 땅에 남는다. 땅에서 본 결과는 메시가 가만히 있을 때와
// 같다.
TEST(RetargetPlant_StaysOnTheGroundWhenTheMeshMoves) {
    IkScene scene(604);
    RandomStream& random = scene.random;
    for (const PlantBlendMethod method :
         {PlantBlendMethod::Spring, PlantBlendMethod::MoveTowards}) {
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = method;
        PlantedGoal still;
        PlantedGoal carried;
        Transform3d mesh = Transform3d::Identity();
        for (uint32 frame = 0; frame < 120; ++frame) {
            // 땅에서 본 목표다.
            const Vec3d goal(static_cast<double>(frame) * 0.7, ik_test::RandomVector(random, 1.0).y,
                             0);
            const Transform3d next(
                Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.02 * static_cast<double>(frame)),
                Vec3d(3.0 * static_cast<double>(frame), 5, 0), Vec3d::One());
            // 앞의 메시에서 땅으로, 땅에서 이번 메시로 간다.
            const Transform3d motion = mesh.RelativeToDiscardShear(next);
            mesh = next;
            const double speed = frame / 20 % 2 == 0 ? Still : Moving;
            still.Advance(settings, goal, speed, Frame);
            carried.Carry(motion);
            const auto local = next.TryInverseTransformPoint(goal);
            REQUIRE(local);
            carried.Advance(settings, local.Value(), speed, Frame);
            CHECK(ik_test::NearPoint(still.Position(), next.TransformPoint(carried.Position()),
                                     1.0e-6));
        }
    }
}

TEST(RetargetPlant_HoldsTheFootInTheScene) {
    PlantScene scene(605);
    scene.settings.alpha = 0.5f;
    scene.settings.chains[0].alpha = 0.8f;
    REQUIRE(scene.BindPlant());
    CHECK(scene.binding->Issues().IsEmpty());
    scene.PoseSource();
    (void)scene.Step(Still);
    const Vec3d plant = scene.PlainGoal();
    CHECK(ik_test::NearPoint(plant, scene.Foot(), 1.0e-3));
    const Quatd hand = scene.result[scene.target.Find("hand_l")].rotation;

    // 메시가 5cm 앞으로 가면 고정한 자리는 그만큼 뒤에 있다.
    scene.PoseSource();
    const Transform3d motion(Quatd::Identity(), Vec3d(-5, 0, 0), Vec3d::One());
    CHECK(!scene.Step(Still, Frame, motion).hasInvalidMotion);
    const Vec3d held = plant + motion.translation;
    CHECK(ik_test::NearPoint(Lerp(scene.PlainGoal(), held, 0.4), scene.Foot(), 1.0e-3));
    CHECK(AngularDistance(hand, scene.result[scene.target.Find("hand_l")].rotation) > 0.01);

    // 지난 시간이 없으면 기억을 바꾸지 않는다. 커브도, 메시가 움직인 것도 보지 않는다.
    for (uint32 again = 0; again < 3; ++again) {
        (void)scene.Step(Moving, 0.0, motion);
        CHECK(ik_test::NearPoint(Lerp(scene.PlainGoal(), held, 0.4), scene.Foot(), 1.0e-3));
    }

    // 움직인 것의 크기는 보지 않는다.
    Transform3d scaled = Transform3d::Identity();
    scaled.scale = Vec3d::One() * 3.0;
    (void)scene.Step(Still, Frame, scaled);
    CHECK(ik_test::NearPoint(Lerp(scene.PlainGoal(), held, 0.4), scene.Foot(), 1.0e-3));

    // 유한하지 않으면 움직이지 않은 것이고, 알린다.
    for (const bool breaksRotation : {false, true}) {
        Transform3d broken = motion;
        if (breaksRotation) {
            broken.rotation = Quatd(0, 0, 0, 0);
        } else {
            broken.translation.y = static_cast<double>(NotANumber);
        }

        const RetargetResult answer = scene.Step(Still, Frame, broken);
        CHECK(answer.hasInvalidMotion);
        CHECK(answer.rejectedStep == RetargetResult::None);
        CHECK(ik_test::NearPoint(Lerp(scene.PlainGoal(), held, 0.4), scene.Foot(), 1.0e-3));
    }
}

// 발이 빠졌다가 돌아오거나, step이나 IK가 쉬었다가 돌면 예전 자리로 끌려가지 않는다.
TEST(RetargetPlant_ForgetsWhileTheGoalIsOff) {
    for (uint32 kind = 0; kind < 4; ++kind) {
        PlantScene scene(606);
        REQUIRE(scene.BindPlant(0));
        scene.PoseSource();
        (void)scene.Step(Still);
        scene.PoseSource();
        (void)scene.Step(Still);
        CHECK(Distance(scene.PlainGoal(), scene.Foot()) > 1.0);
        switch (kind) {
        case 0: {
            Array<uint16> evaluated(scene.allocator);
            for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
                if (bone != scene.target.Find("toe_l")) {
                    REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
                }
            }

            const Array<Transform3f> component = scene.source.PoseComponent();
            RetargetInput input;
            input.source = component.View();
            input.deltaSeconds = Frame;
            input.curves = {&scene.curve, 1};
            (void)scene.runner.Run(input, scene.local.View(), evaluated.View());
            CHECK(scene.reach.enabledGoals == 3);
            break;
        }
        case 1:
            scene.lod = 1;
            (void)scene.Step(Still);
            CHECK(ik_test::NearPoint(scene.PlainGoal(), scene.Foot(), 1.0e-3));
            scene.lod = 0;
            break;
        case 2:
            scene.isIkEnabled = false;
            (void)scene.Step(Still);
            scene.isIkEnabled = true;
            break;
        default:
            scene.runner.Forget();
            break;
        }

        (void)scene.Step(Still);
        CHECK(ik_test::NearPoint(scene.PlainGoal(), scene.Foot(), 1.0e-3));
    }
}

// 커브의 이름이 같으면 앞의 것이다. 없거나 유한하지 않으면 고정하지 않는다.
TEST(RetargetPlant_ReadsTheFirstCurve) {
    PlantScene scene(607);
    const Name name = scene.Intern("speed_l");
    const RetargetCurve curves[] = {{scene.Intern("other"), 1.0f}, {name, 3.0f}, {name, 90.0f}};
    CHECK(FindRetargetCurve(curves, name).Value() == 3.0f);
    CHECK(FindRetargetCurve(curves, scene.Intern("other")).Value() == 1.0f);
    CHECK(!FindRetargetCurve(curves, scene.Intern("missing")).HasValue());
    CHECK(!FindRetargetCurve({}, name).HasValue());
    const RetargetCurve broken[] = {{name, NotANumber}, {name, 3.0f}};
    CHECK(!FindRetargetCurve(broken, name).HasValue());
}

TEST(RetargetPlant_RestsWithNothingToDo) {
    for (uint32 kind = 0; kind < 9; ++kind) {
        PlantScene scene(608);
        SpeedPlantGoalStepSettings& settings = scene.settings;
        float* const values[] = {
            &settings.alpha,         &settings.speedThreshold,   &settings.springStrength,
            &settings.maxBlendSpeed, &settings.timeToMaxSpeedMs, &settings.arrivalSpeedGain};
        const bool isReported = kind < 6;
        if (isReported) {
            *values[kind] = NotANumber;
        } else if (kind == 6) {
            settings.alpha = 0.0f;
        } else if (kind == 7) {
            settings.chains[0].speedCurve = {};
        } else {
            settings.chains[0].alpha = 0.0f;
        }

        REQUIRE(scene.BindPlant());
        CHECK(scene.CountIssues(Issue::InvalidSetting, "") == (isReported ? 1u : 0u));
        CHECK(scene.binding->Issues().Size() == (isReported ? 1u : 0u));
        for (uint32 frame = 0; frame < 2; ++frame) {
            scene.PoseSource();
            (void)scene.Step(Still);
            CHECK(ik_test::NearPoint(scene.PlainGoal(), scene.Foot(), 1.0e-3));
        }
    }
}

// 범위를 벗어난 설정은 끝으로 맞춘다. 스프링의 세기가 0이면 발이 영원히 멈춘다.
TEST(RetargetPlant_LimitsTheSettings) {
    for (const PlantBlendMethod method :
         {PlantBlendMethod::Spring, PlantBlendMethod::MoveTowards}) {
        PlantScene low(609);
        PlantScene limit(609);
        for (PlantScene* const scene : {&low, &limit}) {
            scene->settings.blendMethod = method;
        }

        low.settings.springStrength = -5.0f;
        limit.settings.springStrength = 0.1f;
        low.settings.timeToMaxSpeedMs = 0.0f;
        limit.settings.timeToMaxSpeedMs = 1.0f;
        low.settings.arrivalSpeedGain = 0.0f;
        limit.settings.arrivalSpeedGain = 0.001f;
        for (PlantScene* const scene : {&low, &limit}) {
            REQUIRE(scene->BindPlant());
            for (uint32 frame = 0; frame < 6; ++frame) {
                // 딛은 뒤에 한 번 움직이고 멈춘다. 뛰는 목표는 바로 따라잡는다.
                if (frame < 2) {
                    scene->PoseSource();
                }

                (void)scene->Step(frame < 3 ? Still : Moving);
                CHECK(scene->Foot().IsFinite());
            }
        }

        CHECK(ik_test::NearPoint(low.Foot(), limit.Foot(), 1.0e-6));
        // 아직 따라잡지 못했다.
        CHECK(Distance(low.PlainGoal(), low.Foot()) > 0.1);
    }
}

TEST(RetargetPlant_FailsWithoutMemory) {
    PlantScene scene(610);
    REQUIRE(scene.BindPlant());
    const auto make = [&](Allocator& allocator) noexcept {
        return SpeedPlantGoalStep::Make(scene.settings, allocator).Error();
    };
    test::NFailAllocator counted(scene.allocator);
    CHECK(make(counted) == ErrorCode::None);
    CHECK(counted.Attempts() == 2);
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        failing.FailOnAttempt(attempt);
        CHECK(make(failing) == ErrorCode::OutOfMemory);
    }
}

} // namespace rocks::retarget_plant_tests_file
