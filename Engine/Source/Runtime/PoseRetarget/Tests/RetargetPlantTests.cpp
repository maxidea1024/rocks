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
#include <PoseRetarget/RetargetRunInfo.h>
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

void Advance(PlantedGoal& memory, const SpeedPlantGoalStepSettings& settings, const Vec3d& goal,
             Optional<double> speed, double deltaSeconds,
             const Transform3d& motion = Transform3d::Identity(),
             const Quatd& rotation = Quatd::Identity()) noexcept {
    memory.Advance(settings, {.position = goal,
                              .rotation = rotation,
                              .speed = speed,
                              .motion = motion,
                              .deltaSeconds = deltaSeconds});
}

// 멀어지거나 돌아도 풀지 않게 한다. UE와 같다.
void RemoveLimits(SpeedPlantGoalStepSettings& settings) noexcept {
    settings.unplantDistance = 0.0f;
    settings.unplantAngle = 0.0f;
}

// 왼발만 고정하는 장면이다. 커브 이름은 speed_l이다.
struct PlantScene : IkScene {
    explicit PlantScene(uint64 seed) noexcept : IkScene(seed), settings(allocator) {
        AddLimbGoals();
        RemoveLimits(settings);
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
        RemoveLimits(settings);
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

            // 가끔 화면이 오래 멈춘다.
            const double hitch = random.NextDouble01() < 0.03 ? 20.0 : 1.0;
            const double delta = Frame * (0.5 + random.NextDouble01()) * hitch;
            goal += velocity * delta;
            Advance(memory, settings, goal, speed, delta);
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
    Advance(memory, settings, goal, Still, Frame);
    for (uint32 frame = 0; frame < 30; ++frame) {
        goal += Vec3d(1, 0, 0);
        Advance(memory, settings, goal, Still, Frame);
        CHECK(memory.Position() == Vec3d::Zero());
    }

    double last = Distance(memory.Position(), goal);
    CHECK(last == 30.0);
    uint32 frames = 0;
    while (memory.Position() != goal && frames < 200) {
        goal += Vec3d(0, 1, 0);
        Advance(memory, settings, goal, Moving, Frame);
        const double distance = Distance(memory.Position(), goal);
        CHECK(distance <= last);
        last = distance;
        ++frames;
    }

    CHECK(frames > 5);
    CHECK(frames < 60);
    // 다시 디디면 지금 목표에 고정한다.
    const Vec3d planted = goal + Vec3d(0, 0, 1);
    Advance(memory, settings, planted, Still, Frame);
    Advance(memory, settings, planted + Vec3d(5, 5, 5), Still, Frame);
    CHECK(memory.Position() == planted);
}

// 따라잡기 전에 다시 디뎌도 고정한 자리까지 간다. 느리게 움직이는 목표에 끌려가지 않는다.
TEST(RetargetPlant_ReachesThePlantWhileTheGoalDrifts) {
    IkScene scene(602);
    SpeedPlantGoalStepSettings settings(scene.allocator);
    settings.blendMethod = PlantBlendMethod::MoveTowards;
    PlantedGoal memory;
    Advance(memory, settings, Vec3d::Zero(), Still, Frame);
    Advance(memory, settings, Vec3d(20, 0, 0), Moving, Frame);
    const Vec3d plant(20, 0, 0);
    Vec3d goal = plant;
    for (uint32 frame = 0; frame < 120; ++frame) {
        Advance(memory, settings, goal, 10.0, Frame);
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
        RemoveLimits(settings);
        PlantedGoal memory;
        const Vec3d plant(3, 4, 5);
        const Vec3d goal(43, 4, 5);
        // 커브가 없으면 시작하지 않는다. 음수도 없는 것이다.
        Advance(memory, settings, goal, {}, Frame);
        CHECK(!memory.IsStarted());
        Advance(memory, settings, goal, -1.0, Frame);
        CHECK(!memory.IsStarted());
        for (uint32 frame = 0; frame < 10; ++frame) {
            Advance(memory, settings, frame == 0 ? plant : goal, Still, Frame);
        }

        CHECK(ik_test::NearPoint(plant, Blended(memory, goal), 1.0e-9));
        Vec3d last = Blended(memory, goal);
        // 음수와 없는 것이 섞여도 같다.
        for (uint32 frame = 0; frame < 6; ++frame) {
            Advance(memory, settings, goal,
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
            Advance(back, settings, goal, Moving, Frame);
        }

        CHECK(math::Abs(back.Weight() - 1.0) < 1.0e-9);
        for (uint32 frame = 0; frame < 7; ++frame) {
            Advance(memory, settings, goal, {}, Frame);
        }

        CHECK(!memory.IsStarted());
        CHECK(Blended(memory, goal) == goal);
        // 새로 시작하면 지금 목표에서 시작한다.
        Advance(memory, settings, goal, Moving, Frame);
        CHECK(ik_test::NearPoint(goal, memory.Position(), 1.0e-9));
    }
}

// 놓은 발은 메시와 함께 간다. 캐릭터가 빨리 달리거나 떨어져도 뒤처지지 않는다.
TEST(RetargetPlant_FollowsTheMeshWhenLifted) {
    for (const PlantBlendMethod method :
         {PlantBlendMethod::Spring, PlantBlendMethod::MoveTowards}) {
        IkScene scene(604);
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = method;
        PlantedGoal still;
        PlantedGoal carried;
        const Transform3d motion(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.03), Vec3d(-10, 0, 16),
                                 Vec3d::One());
        for (uint32 frame = 0; frame < 60; ++frame) {
            const Vec3d goal(20.0 * math::Sin(0.2 * static_cast<double>(frame)), 5, 0);
            Advance(still, settings, goal, Moving, Frame);
            Advance(carried, settings, goal, Moving, Frame, motion);
            CHECK(still.Position() == carried.Position());
        }
    }
}

// 고정한 발은 땅에 남는다.
TEST(RetargetPlant_StaysOnTheGroundWhenTheMeshMoves) {
    for (const PlantBlendMethod method :
         {PlantBlendMethod::Spring, PlantBlendMethod::MoveTowards}) {
        IkScene scene(604);
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = method;
        RemoveLimits(settings);
        PlantedGoal memory;
        const Vec3d plant(10, 5, 0);
        Transform3d mesh = Transform3d::Identity();
        for (uint32 frame = 0; frame < 60; ++frame) {
            const double at = static_cast<double>(frame);
            const Transform3d next(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.02 * at),
                                   Vec3d(3.0 * at, at, 0), Vec3d::One());
            // 첫 프레임에 움직인 것은 시작한 자리에 영향이 없다.
            const Transform3d motion =
                frame == 0 ? Transform3d(Quatd::Identity(), Vec3d(9, 9, 9), Vec3d::One())
                           : mesh.RelativeToDiscardShear(next);
            mesh = next;
            // 목표는 몸에 붙어 있다.
            Advance(memory, settings, plant, Still, Frame, motion);
            CHECK(ik_test::NearPoint(plant, next.TransformPoint(memory.Position()), 1.0e-9));
        }
    }
}

// 딛는 중에 메시가 돌아도, 발은 땅에서 같은 길로 자리에 닿는다.
TEST(RetargetPlant_SettlesOnTheGroundWhileTheMeshTurns) {
    IkScene scene(620);
    SpeedPlantGoalStepSettings settings(scene.allocator);
    RemoveLimits(settings);
    PlantedGoal still;
    PlantedGoal turning;
    for (uint32 frame = 0; frame < 6; ++frame) {
        const Vec3d goal(5.0 * static_cast<double>(frame), 0, 0);
        Advance(still, settings, goal, Moving, Frame);
        Advance(turning, settings, goal, Moving, Frame);
    }

    const Vec3d plant(25, 0, 0);
    Transform3d mesh = Transform3d::Identity();
    double farthest = 0.0;
    for (uint32 frame = 0; frame < 40; ++frame) {
        const Transform3d next(
            Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.1 * static_cast<double>(frame)),
            Vec3d::Zero(), Vec3d::One());
        const Vec3d goal = next.rotation.UnrotateVector(plant);
        Advance(turning, settings, goal, Still, Frame, mesh.RelativeToDiscardShear(next));
        Advance(still, settings, plant, Still, Frame);
        mesh = next;
        CHECK(
            ik_test::NearPoint(still.Position(), next.TransformPoint(turning.Position()), 1.0e-9));
        farthest = math::Max(farthest, Distance(still.Position(), plant));
    }

    CHECK(farthest > 1.0);
}

// 달리는 몸에서 딛거나 떼도 발의 속도가 이어진다.
TEST(RetargetPlant_KeepsTheVelocityWhenThePlantChanges) {
    constexpr double Short = 1.0 / 600.0;
    constexpr double Speed = 300.0;
    const Transform3d motion(Quatd::Identity(), Vec3d(-Speed * Short, 0, 0), Vec3d::One());
    IkScene scene(612);
    SpeedPlantGoalStepSettings settings(scene.allocator);
    PlantedGoal memory;
    Vec3d last = Vec3d::Zero();
    double lastSpeed = 0.0;
    double slowest = 0.0;
    double fastest = -Speed;
    for (uint32 frame = 0; frame < 180; ++frame) {
        // 놓은 발에서 시작해 딛고 다시 뗀다.
        const bool isStill = frame >= 60 && frame < 120;
        Advance(memory, settings, Vec3d::Zero(), isStill ? Still : Moving, Short, motion);
        const double speed = (memory.Position().x - last.x) / Short;
        CHECK(math::Abs(speed - lastSpeed) < 40.0);
        slowest = math::Min(slowest, speed);
        if (frame >= 120) {
            fastest = math::Max(fastest, speed);
        }

        last = memory.Position();
        lastSpeed = speed;
    }

    // 고정한 동안은 땅과 함께 뒤로 가고, 뗀 뒤에는 앞으로 따라잡는다.
    CHECK(slowest < -0.5 * Speed);
    CHECK(fastest > 20.0);
}

// 프로필이 섞는 방식을 바꿔도 고정한 발은 그 자리에 있다(5.2절).
TEST(RetargetPlant_StaysWhenTheMethodChanges) {
    SystemAllocator allocator;
    SpeedPlantGoalStepSettings settings(allocator);
    RemoveLimits(settings);
    settings.blendMethod = PlantBlendMethod::MoveTowards;
    PlantedGoal memory;
    Vec3d goal = Vec3d::Zero();
    const auto play = [&](uint32 frames, double body, double foot, double speed) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            // 몸이 body의 속도로 앞으로 가면 땅은 뒤로 간다.
            const Transform3d motion(Quatd::Identity(), Vec3d(-body * Frame, 0, 0), Vec3d::One());
            goal.x += foot * Frame;
            Advance(memory, settings, goal, speed, Frame, motion);
        }
    };
    // 서 있다가 떼고, 달리다가 딛고, 멈춘다. 딛고 뗄 때의 몸의 속도가 달라도 속도가 쌓이지 않는다.
    play(10, 0.0, 0.0, Still);
    for (uint32 round = 0; round < 6; ++round) {
        play(20, 0.0, 30.0, Moving);
        play(20, 400.0, -30.0, Moving);
        play(4, 400.0, -400.0, Still);
        play(20, 0.0, 0.0, Still);
    }

    const Vec3d planted = memory.Position();
    settings.blendMethod = PlantBlendMethod::Spring;
    for (uint32 frame = 0; frame < 60; ++frame) {
        play(1, 0.0, 0.0, Still);
        CHECK(ik_test::NearPoint(memory.Position(), planted, 1.0e-6));
    }
}

// 스프링으로 바꾸면 움직이던 속도에서 잇는다.
TEST(RetargetPlant_KeepsTheSpeedWhenTheMethodChanges) {
    SystemAllocator allocator;
    SpeedPlantGoalStepSettings settings(allocator);
    RemoveLimits(settings);
    settings.springStrength = 0.5f;
    settings.blendMethod = PlantBlendMethod::MoveTowards;
    PlantedGoal memory;
    constexpr double Speed = 120.0;
    Vec3d goal = Vec3d::Zero();
    Vec3d last = Vec3d::Zero();
    for (uint32 frame = 0; frame <= 10; ++frame) {
        settings.blendMethod =
            frame < 10 ? PlantBlendMethod::MoveTowards : PlantBlendMethod::Spring;
        goal.y += Speed * Frame;
        Advance(memory, settings, goal, Moving, Frame);
        const double moved = Distance(memory.Position(), last) / Frame;
        // 고정하지 않은 첫 프레임은 목표에서 시작한다.
        CHECK(frame == 0 || (moved > 0.8 * Speed && moved < 1.05 * Speed));
        last = memory.Position();
    }
}

// 스프링은 목표보다 늦다. MoveTowards로 바꾸면 한 번에 붙지 않고 따라잡는다.
TEST(RetargetPlant_CatchesUpWhenTheMethodChanges) {
    SystemAllocator allocator;
    SpeedPlantGoalStepSettings settings(allocator);
    RemoveLimits(settings);
    PlantedGoal memory;
    constexpr double Speed = 360.0;
    Vec3d goal = Vec3d::Zero();
    const auto play = [&]() noexcept {
        const Vec3d before = memory.Position();
        goal.x += Speed * Frame;
        Advance(memory, settings, goal, Moving, Frame);
        return Distance(memory.Position(), before);
    };
    for (uint32 frame = 0; frame < 40; ++frame) {
        (void)play();
    }

    const double behind = Distance(memory.Position(), goal);
    CHECK(behind > 10.0);
    settings.blendMethod = PlantBlendMethod::MoveTowards;
    const double fastest = static_cast<double>(settings.maxBlendSpeed) * Frame;
    for (uint32 frame = 0; frame < 60; ++frame) {
        CHECK(play() <= fastest + 1.0e-6);
        if (frame == 0) {
            // 처음에는 거의 가속하지 않는다.
            CHECK(Distance(memory.Position(), goal) > 0.9 * behind);
        }
    }

    CHECK(ik_test::NearPoint(memory.Position(), goal, 1.0e-9));
}

// 클립은 서 있는데 캐릭터만 움직이면, 발이 정한 거리에서 풀려 몸을 따라온다.
TEST(RetargetPlant_LetsGoWhenTheBodyLeaves) {
    const Transform3d motion(Quatd::Identity(), Vec3d(-5, 0, 0), Vec3d::One());
    for (const PlantBlendMethod method :
         {PlantBlendMethod::Spring, PlantBlendMethod::MoveTowards}) {
        IkScene scene(613);
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = method;
        double farthest = 0.0;
        double nearest = 100.0;
        PlantedGoal memory;
        for (uint32 frame = 0; frame < 240; ++frame) {
            Advance(memory, settings, Vec3d::Zero(), Still, Frame, motion);
            farthest = math::Max(farthest, memory.Position().Length());
            if (frame > 60) {
                nearest = math::Min(nearest, memory.Position().Length());
            }
        }

        CHECK(farthest >= 30.0);
        // 스프링은 놓은 뒤에도 땅의 속도가 남아 조금 더 간다.
        CHECK(farthest < 45.0);
        CHECK(nearest < 20.0);

        // 0이면 거리를 보지 않는다.
        RemoveLimits(settings);
        PlantedGoal unlimited;
        for (uint32 frame = 0; frame < 60; ++frame) {
            Advance(unlimited, settings, Vec3d::Zero(), Still, Frame, motion);
        }

        CHECK(math::Abs(unlimited.Position().x + 59.0 * 5.0) < 1.0e-9);
    }
}

// 제자리에서 돌면 정한 각에서 풀려 두 발이 엇갈리지 않는다.
TEST(RetargetPlant_LetsGoWhenTheBodyTurns) {
    constexpr double Turn = -0.05;
    const Transform3d motion(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), Turn), Vec3d::Zero(),
                             Vec3d::One());
    const Vec3d goal(15, 0, 0);
    // 45도에 한 프레임을 더 돈 만큼의 거리다.
    const double limit =
        2.0 * 15.0 * math::Sin(0.5 * (math::DegreesToRadians(45.0) - Turn)) + 1.0e-9;
    for (uint32 kind = 0; kind < 3; ++kind) {
        IkScene scene(614);
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = PlantBlendMethod::MoveTowards;
        settings.unplantDistance = kind == 1 ? 0.0f : 35.0f;
        settings.unplantAngle = kind == 2 ? 0.0f : 45.0f;
        PlantedGoal memory;
        double farthest = 0.0;
        for (uint32 frame = 0; frame < 150; ++frame) {
            Advance(memory, settings, goal, Still, Frame, motion);
            farthest = math::Max(farthest, Distance(memory.Position(), goal));
        }

        CHECK(farthest > 11.0);
        CHECK((farthest <= limit) == (kind != 2));
    }
}

// 클립 안에서 목표가 돌아도 푼다. 뒤꿈치를 드는 것처럼 기우는 것은 보지 않는다.
TEST(RetargetPlant_SeesOnlyTheYawOfTheGoal) {
    for (const bool isYaw : {false, true}) {
        IkScene scene(615);
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = PlantBlendMethod::MoveTowards;
        const Quatd start = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.7);
        const Vec3d axis = isYaw ? Vec3d::UnitZ() : Vec3d::UnitY();
        const Vec3d plant(1, 2, 3);
        const Vec3d goal(21, 2, 3);
        const Transform3d stay = Transform3d::Identity();
        PlantedGoal memory;
        Advance(memory, settings, plant, Still, Frame, stay, start);
        // 40도에서는 아직 고정한 채다. 부호가 반대인 같은 회전도 같다.
        const Quatd below = Quatd::FromUnitAxisAngle(axis, math::DegreesToRadians(40.0)) * start;
        Advance(memory, settings, goal, Still, Frame, stay, below);
        Advance(memory, settings, goal, Still, Frame, stay,
                Quatd(-below.x, -below.y, -below.z, -below.w));
        CHECK(memory.Position() == plant);
        const Quatd above = Quatd::FromUnitAxisAngle(axis, math::DegreesToRadians(-50.0)) * start;
        for (uint32 frame = 0; frame < 3; ++frame) {
            Advance(memory, settings, goal, Still, Frame, stay, above);
        }

        CHECK((memory.Position() == plant) == !isYaw);
    }
}

// 멀어져서 놓은 발은 거의 따라잡은 뒤에야 다시 고정한다. 발을 뗐다가 디디면 바로 고정한다.
TEST(RetargetPlant_PlantsAgainAfterCatchingUp) {
    for (const bool isLifted : {false, true}) {
        IkScene scene(616);
        SpeedPlantGoalStepSettings settings(scene.allocator);
        settings.blendMethod = PlantBlendMethod::MoveTowards;
        PlantedGoal memory;
        Advance(memory, settings, Vec3d::Zero(), Still, Frame);
        Vec3d goal = Vec3d::Zero();
        Vec3d plant = Vec3d::Zero();
        uint32 pulledAt = 0;
        uint32 plantedAt = 0;
        for (uint32 frame = 1; frame < 100; ++frame) {
            // 40cm까지 멀어진 뒤에는 옆으로 조금씩만 간다.
            goal += Vec3d(frame <= 8 ? 5.0 : 0.0, 0.1, 0);
            const bool isUp = isLifted && pulledAt > 0 && frame == pulledAt + 2;
            const bool isNear = Distance(memory.Position(), goal) <= 35.0 * 0.35;
            const bool wasLifted = isLifted && frame > pulledAt + 2;
            if (pulledAt > 0 && plantedAt == 0 && !isUp && (isNear || wasLifted)) {
                plantedAt = frame;
                plant = goal;
            }

            if (pulledAt == 0 && goal.Length() > 35.0) {
                pulledAt = frame;
            }

            Advance(memory, settings, goal, isUp ? Moving : Still, Frame);
        }

        CHECK(isLifted ? plantedAt == pulledAt + 3 : plantedAt > pulledAt + 3);
        CHECK(memory.Position() == plant);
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

// 디버그 표시에는 지금 땅에 붙든 목표만 고정한 것이다.
TEST(RetargetPlant_TellsWhichGoalsArePlanted) {
    PlantScene scene(616);
    REQUIRE(scene.BindPlant(0));
    RetargetRunInfo info(scene.allocator);
    const auto planted = [&]() noexcept {
        CHECK(scene.runner.Describe(info));
        uint32 count = 0;
        for (const RetargetRunInfo::Goal& goal : info.goals) {
            count += goal.isPlanted ? 1 : 0;
            CHECK((!goal.isPlanted || goal.chain == scene.Intern("leg_l")));
        }

        return count;
    };
    scene.PoseSource();
    (void)scene.Step(Still);
    CHECK(planted() == 1);
    (void)scene.Step(Moving);
    CHECK(planted() == 0);
    (void)scene.Step(Still);
    CHECK(planted() == 1);
    // 시간이 가지 않은 프레임도 그대로다.
    (void)scene.Step(Moving, 0.0);
    CHECK(planted() == 1);
    scene.lod = 1;
    (void)scene.Step(Still);
    CHECK(planted() == 0);
    REQUIRE(info.resting.Size() == 1);
    CHECK(info.resting[0].goalStep == 0);
    CHECK(info.resting[0].reason == RetargetRunInfo::RestReason::PastLod);
}

// 커브의 이름이 같으면 앞의 것이다. 없거나 유한하지 않으면 고정하지 않는다.
// 시간이 가지 않은 프레임에 목표가 쉬어도 고정한 자리는 남는다. 본 하나만 물을 때가 그렇다.
TEST(RetargetPlant_KeepsThePlantWhenTimeStands) {
    for (uint32 kind = 0; kind < 3; ++kind) {
        PlantScene scene(606);
        REQUIRE(scene.BindPlant(0));
        scene.PoseSource();
        (void)scene.Step(Still);
        scene.PoseSource();
        (void)scene.Step(Still);
        const Vec3d planted = scene.Foot();
        CHECK(Distance(scene.PlainGoal(), planted) > 1.0);
        Array<uint16> evaluated(scene.allocator);
        for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
            if (kind != 0 || bone != scene.target.Find("toe_l")) {
                REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
            }
        }

        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        input.curves = {&scene.curve, 1};
        input.lod = kind == 1 ? 1 : 0;
        input.isIkEnabled = kind != 2;
        (void)scene.runner.Run(input, scene.local.View(), evaluated.View());
        (void)scene.Step(Still);
        CHECK(ik_test::NearPoint(planted, scene.Foot(), 1.0e-3));
    }
}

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

// 찾은 커브가 없으면 결과에 적는다. 지난 시간이 없는 프레임도 같다. 꺼진 목표의 것은 찾지 않는다.
TEST(RetargetPlant_TellsTheMissingCurve) {
    PlantScene scene(617);
    SpeedPlantGoalSettings right;
    right.chain = scene.Intern("leg_r");
    right.speedCurve = scene.Intern("speed_r");
    REQUIRE(scene.settings.chains.TryPushBack(right));
    REQUIRE(scene.BindPlant());
    scene.PoseSource();
    for (const double delta : {Frame, 0.0}) {
        CHECK(scene.Step(Still, delta).missingCurve == right.speedCurve);
    }

    scene.curve.name = scene.Intern("other");
    // 도는 차례에서 앞의 것이다.
    CHECK(scene.Step(Still).missingCurve == scene.Intern("speed_l"));
    scene.isIkEnabled = false;
    CHECK(scene.Step(Still).missingCurve == Name{});

    PlantScene found(617);
    REQUIRE(found.BindPlant());
    found.PoseSource();
    CHECK(found.Step(Still).missingCurve == Name{});
}

// 커브가 사라지면 발이 고정한 자리에서 목표로 천천히 간다.
TEST(RetargetPlant_FadesInTheScene) {
    PlantScene scene(621);
    scene.settings.alpha = 0.8f;
    REQUIRE(scene.BindPlant());
    scene.PoseSource();
    (void)scene.Step(Still);
    const Vec3d plant = scene.PlainGoal();
    scene.PoseSource();
    (void)scene.Step(Still);
    const Vec3d goal = scene.PlainGoal();
    CHECK(Distance(plant, goal) > 1.0);
    CHECK(ik_test::NearPoint(Lerp(goal, plant, 0.8), scene.Foot(), 1.0e-3));
    scene.curve.name = scene.Intern("other");
    // 0.2초에 사라진다. 고정은 바로 풀려 스프링이 목표로 끈다.
    (void)scene.Step(Still, 0.1);
    PlantedGoal memory;
    Advance(memory, scene.settings, plant, Still, Frame);
    Advance(memory, scene.settings, goal, Still, Frame);
    Advance(memory, scene.settings, goal, {}, 0.1);
    CHECK(math::Abs(memory.Weight() - 0.5) < 1.0e-9);
    CHECK(Distance(memory.Position(), goal) > 0.5);
    CHECK(ik_test::NearPoint(Lerp(goal, memory.Position(), 0.4), scene.Foot(), 1.0e-3));
    (void)scene.Step(Still, 0.2);
    CHECK(ik_test::NearPoint(goal, scene.Foot(), 1.0e-3));
}

// 쓸 수 없는 시간은 0으로 보고 알린다. 기억이 상하지 않는다.
TEST(RetargetPlant_KeepsTheMemoryWithAnInvalidTime) {
    PlantScene scene(618);
    REQUIRE(scene.BindPlant());
    scene.PoseSource();
    CHECK(!scene.Step(Still).hasInvalidTime);
    CHECK(!scene.Step(Still, 0.0).hasInvalidTime);
    const Vec3d plant = scene.PlainGoal();
    scene.PoseSource();
    for (const double time : {platform::PlatformMath::QuietNaN<double>(),
                              platform::PlatformMath::Infinity<double>(), -Frame}) {
        const RetargetResult answer = scene.Step(Moving, time);
        CHECK(answer.hasInvalidTime);
        CHECK(answer.rejectedStep == RetargetResult::None);
        CHECK(ik_test::NearPoint(plant, scene.Foot(), 1.0e-3));
    }

    CHECK(!scene.Step(Still).hasInvalidTime);
    CHECK(ik_test::NearPoint(plant, scene.Foot(), 1.0e-3));
}

// 장면에서 목표의 회전과 메시가 움직인 것이 한도에 닿으면 놓는다.
TEST(RetargetPlant_LetsGoInTheScene) {
    for (const bool isTurned : {false, true}) {
        PlantScene scene(619);
        scene.settings.unplantDistance = isTurned ? 0.0f : 20.0f;
        scene.settings.unplantAngle = isTurned ? 30.0f : 0.0f;
        scene.settings.blendMethod = PlantBlendMethod::MoveTowards;
        REQUIRE(scene.BindPlant());
        scene.PoseSource();
        (void)scene.Step(Still);
        const Vec3d plant = scene.PlainGoal();
        const Transform3d motion(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), isTurned ? 0.3 : 0.0),
                                 isTurned ? Vec3d::Zero() : Vec3d(-15, 0, 0), Vec3d::One());
        (void)scene.Step(Still, Frame, motion);
        const Vec3d held = motion.rotation.RotateVector(plant) + motion.translation;
        CHECK(ik_test::NearPoint(held, scene.Foot(), 1.0e-3));
        (void)scene.Step(Still, Frame, motion);
        const Vec3d dragged = motion.rotation.RotateVector(held) + motion.translation;
        CHECK(Distance(scene.Foot(), dragged) > 1.0);
        CHECK(Distance(scene.Foot(), plant) <= Distance(held, plant) + 1.0e-3);
    }
}

TEST(RetargetPlant_RestsWithNothingToDo) {
    for (uint32 kind = 0; kind < 11; ++kind) {
        PlantScene scene(608);
        SpeedPlantGoalStepSettings& settings = scene.settings;
        float* const values[] = {
            &settings.alpha,           &settings.speedThreshold,   &settings.springStrength,
            &settings.maxBlendSpeed,   &settings.timeToMaxSpeedMs, &settings.arrivalSpeedGain,
            &settings.unplantDistance, &settings.unplantAngle};
        const bool isReported = kind < 8;
        if (isReported) {
            *values[kind] = NotANumber;
        } else if (kind == 8) {
            settings.alpha = 0.0f;
        } else if (kind == 9) {
            settings.chains[0].speedCurve = {};
        } else {
            settings.chains[0].alpha = 0.0f;
        }

        REQUIRE(scene.BindPlant());
        CHECK(scene.CountIssues(Issue::InvalidSetting, "") == (isReported ? 1u : 0u));
        CHECK(scene.binding->Issues().Size() == (isReported ? 1u : 0u));
        if (kind == 9) {
            // 이름이 없는 커브를 읽지 않는다.
            scene.curve.name = {};
        }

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
