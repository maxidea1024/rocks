// 가는 쪽으로 몸을 돌리는 계산의 시험이다(Docs/Design/MotionWarping 3.8절).
#include "MotionWarpTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>

using namespace rocks;

namespace motion_warp_steering_tests_file {

using namespace rocks::motion_warp_test;

constexpr uint32 Frames = 20;
constexpr double Near = 1.0e-2;
constexpr double NearDegrees = 0.05;
const Vec3d Target(200.0, 100.0, 0.0);

// 1초에 200cm를 고르게 걷는다. 옆으로 100cm 떨어진 목표로 가면 26.6도 비스듬히 간다.
void AddWalk(TestAnimation& animation) noexcept {
    animation.Add(0.0f, Vec3d());
    animation.Add(1.0f, Vec3d(200.0, 0.0, 0.0));
}

double Aside() noexcept {
    return math::RadiansToDegrees(math::Atan2(Target.y, Target.x));
}

MotionWarpEventSettings Steering(Allocator& allocator, float smoothingMs) noexcept {
    MotionWarpEventSettings settings(allocator);
    settings.turnsTowardMovement = true;
    settings.turnSmoothingMs = smoothingMs;
    return settings;
}

double YawOf(const Scene& scene) noexcept {
    const Vec3d forward = scene.ActorRotation().RotateVector(Vec3d(1.0, 0.0, 0.0));
    return math::RadiansToDegrees(math::Atan2(forward.y, forward.x));
}

float TimeAt(uint32 frame) noexcept {
    return static_cast<float>(frame) / static_cast<float>(Frames);
}

// 가는 쪽을 보며 가고, 회전을 마치는 만큼 목표의 방향으로 돌아온다. 몸을 돌려도 길은 같다.
TEST(MotionWarpSteering_TurnsAndReturns) {
    SystemAllocator allocator;
    for (const double wanted : {0.0, 40.0}) {
        for (const double mesh : {0.0, -90.0}) {
            const MotionWarpEventSettings settings = Steering(allocator, 0.0f);
            Scene scene;
            scene.PlaceMesh(Vec3d(0.0, 0.0, -90.0), Yaw(mesh));
            scene.animation.Add(0.0f, Vec3d());
            scene.animation.Add(1.0f, Yaw(-mesh).RotateVector(Vec3d(200.0, 0.0, 0.0)));
            const Vec3d target = Target + Vec3d(0.0, 0.0, -90.0);
            scene.AddWindow(0.0f, 1.0f, settings, target, Yaw(wanted));
            for (uint32 frame = 1; frame <= Frames; ++frame) {
                (void)scene.Play(TimeAt(frame - 1), TimeAt(frame));
                if (wanted == 0.0) {
                    const double time = double{TimeAt(frame)};
                    CHECK(math::Abs(YawOf(scene) - Aside() * (1.0 - time)) < NearDegrees);
                    CHECK(Distance(scene.MeshLocation(), Target * time + Vec3d(0.0, 0.0, -90.0)) <
                          Near);
                }
            }

            CHECK(math::Abs(YawOf(scene) - wanted) < NearDegrees);
            CHECK(Distance(scene.MeshLocation(), target) < Near);
        }
    }
}

// 부드럽게 따라오고, 프레임 길이가 달라도 같은 만큼 돈다. 너무 크게 꺾이면 돌지 않는다.
TEST(MotionWarpSteering_SmoothingAndLimit) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = Steering(allocator, 100.0f);
    for (const uint32 count : {1u, 5u, 40u}) {
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 1.0f, settings, Target);
        scene.PlayInFrames(0.0f, 0.2f, count);
        const double reached = 1.0 - platform::PlatformMath::Exp(-2.0);
        CHECK(math::Abs(YawOf(scene) - Aside() * reached * 0.8) < NearDegrees);
    }

    settings.maxTurnAngle = 20.0f;
    Scene limited;
    AddWalk(limited.animation);
    limited.AddWindow(0.0f, 1.0f, settings, Target);
    limited.PlayInFrames(0.0f, 0.5f, 10);
    CHECK(math::Abs(YawOf(limited)) < NearDegrees);

    // 제자리 애니메이션은 가는 쪽을 잴 수 없다.
    settings.maxTurnAngle = 180.0f;
    Scene standing;
    standing.animation.Add(0.0f, Vec3d());
    standing.AddWindow(0.0f, 1.0f, settings, Target);
    standing.PlayInFrames(0.0f, 0.5f, 10);
    CHECK(math::Abs(YawOf(standing)) < NearDegrees);
}

// 다른 구간이 회전이나 이동을 가져가면 돌아 있던 방향에서 이어 간다. 돌려받아도 튀지 않고 끝에서
// 목표에 닿는다.
TEST(MotionWarpSteering_OtherWindowTakesOver) {
    SystemAllocator allocator;
    const MotionWarpEventSettings steering = Steering(allocator, 100.0f);
    for (const bool takesRotation : {true, false}) {
        MotionWarpEventSettings other(allocator);
        other.warpRotation = takesRotation;
        other.warpTranslation = !takesRotation;
        // 구간의 끝(0.5초, root는 100cm)에서 root보다 60cm 앞이다.
        other.pointSource = MotionWarpPointSource::Fixed;
        other.pointTransform.translation = Vec3(160.0f, 0.0f, 0.0f);
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 1.0f, steering, Target);
        const Vec3d point(170.0, 60.0, 0.0);
        scene.AddWindow(0.3f, 0.5f, other, point);
        for (uint32 frame = 1; frame <= Frames; ++frame) {
            const Vec3d before = scene.MeshLocation();
            const double yaw = YawOf(scene);
            (void)scene.Play(TimeAt(frame - 1), TimeAt(frame));
            CHECK(Distance(scene.MeshLocation(), before) < 25.0);
            CHECK(math::Abs(YawOf(scene) - yaw) < 12.0);
            if (frame == Frames / 2 && !takesRotation) {
                const Vec3d placed = scene.MeshLocation() +
                                     scene.ActorRotation().RotateVector(Vec3d(60.0, 0.0, 0.0));
                CHECK(Distance(placed, point) < Near);
            }

            if (frame > 6 && frame <= Frames / 2) {
                CHECK(scene.Steps()[0].state.turnedToward == 0.0);
            }
        }

        CHECK(Distance(scene.MeshLocation(), Target) < Near &&
              math::Abs(YawOf(scene)) < NearDegrees);
    }
}

// 멈추거나 끄면 몸은 돌아 있던 그대로이고, 다음 움직임도 그 방향을 따른다. 멈춤이 풀리면 목표에
// 닿는다.
TEST(MotionWarpSteering_PausedAndDisabled) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = Steering(allocator, 0.0f);
    for (const bool isDisabled : {false, true}) {
        Scene scene;
        AddWalk(scene.animation);
        MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Target);
        scene.PlayInFrames(0.0f, 0.4f, 8);
        const double yaw = YawOf(scene);
        const Vec3d before = scene.MeshLocation();
        CHECK(math::Abs(yaw - Aside() * 0.6) < NearDegrees);
        if (isDisabled) {
            DisableMotionWarpWindow(scene.Steps(), 0, scene.events);
        } else {
            step.target.mode = MotionWarpTargetMode::KeepAnimation;
        }

        scene.PlayInFrames(0.4f, 0.6f, 4);
        CHECK(math::Abs(YawOf(scene) - yaw) < NearDegrees);
        CHECK(Distance(scene.MeshLocation(),
                       before + scene.ActorRotation().RotateVector(Vec3d(40.0, 0.0, 0.0))) < Near);
        step.target.mode = MotionWarpTargetMode::Warp;
        scene.PlayInFrames(0.6f, 1.0f, 8);
        const bool isThere =
            Distance(scene.MeshLocation(), Target) < Near && math::Abs(YawOf(scene)) < NearDegrees;
        CHECK(isThere != isDisabled);
    }
}

// 다른 구간이 이어받아도 가는 방향은 돌아 있는 몸을 따른다. 겹쳐서 시작하든 건너뛰어 들어서든 같다.
TEST(MotionWarpSteering_HeadingFollowsTheBody) {
    SystemAllocator allocator;
    const MotionWarpEventSettings steering = Steering(allocator, 0.0f);
    MotionWarpEventSettings other(allocator);
    other.warpRotation = false;
    other.separatesSideways = true;
    for (const bool jumps : {false, true}) {
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 0.6f, steering, Vec3d(120.0, 100.0, 0.0));
        const MotionWarpStep& step =
            scene.AddWindow(jumps ? 0.7f : 0.3f, 1.0f, other, Vec3d(200.0, 200.0, 0.0));
        scene.PlayInFrames(0.0f, 0.3f, 6);
        const double yaw = YawOf(scene);
        CHECK(yaw > 10.0);
        const float begin = jumps ? 0.7f : 0.3f;
        (void)scene.Play(begin, begin + 0.05f);
        CHECK(math::Abs(
                  math::RadiansToDegrees(math::Atan2(step.state.heading.y, step.state.heading.x)) -
                  yaw) < NearDegrees);
    }
}

// 제자리에서 조금 흔들리는 애니메이션은 가는 쪽을 정하지 않는다.
TEST(MotionWarpSteering_IgnoresSway) {
    SystemAllocator allocator;
    for (const float smoothing : {0.0f, 100.0f}) {
        const MotionWarpEventSettings settings = Steering(allocator, smoothing);
        Scene scene;
        for (uint32 key = 0; key <= 10; ++key) {
            const double side = key % 2 == 0 ? 0.05 : -0.05;
            scene.animation.Add(static_cast<float>(key) / 10.0f, Vec3d(side, -side, 0.0));
        }

        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(150.0, 50.0, 0.0));
        for (uint32 frame = 0; frame < 60; ++frame) {
            (void)scene.Play(static_cast<float>(frame) / 60.0f,
                             static_cast<float>(frame + 1) / 60.0f);
            CHECK(math::Abs(YawOf(scene)) < NearDegrees);
        }
    }
}

// 돌아 있는 몸으로 뒤로 재생하면 애니메이션 그대로 돌아가고 몸은 돌지 않는다.
TEST(MotionWarpSteering_Backward) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = Steering(allocator, 0.0f);
    for (const bool isDisabled : {false, true}) {
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 1.0f, settings, Target);
        scene.PlayInFrames(0.0f, 0.4f, 8);
        if (isDisabled) {
            DisableMotionWarpWindow(scene.Steps(), 0, scene.events);
        }

        const double yaw = YawOf(scene);
        CHECK(yaw > 10.0);
        const Transform3f motion = scene.Play(0.4f, 0.3f);
        CHECK(Distance(Vec3d(motion.translation), Vec3d(-20.0, 0.0, 0.0)) < Near);
        CHECK(math::Abs(YawOf(scene) - yaw) < NearDegrees);
    }
}

// 가는 쪽이 뒤를 지나 돌면 몸도 짧은 쪽으로 돈다.
TEST(MotionWarpSteering_TurnsTheShortWay) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = Steering(allocator, 100.0f);
    settings.maxTurnAngle = 180.0f;
    settings.translationPace.source = MotionWarpPaceSource::Easing;
    settings.translationPace.easing = BlendEasing::Linear;
    Scene scene;
    AddWalk(scene.animation);
    MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Vec3d(-400.0, 150.0, 0.0));
    step.target.follows = true;
    double previous = YawOf(scene);
    bool isBehind = false;
    for (uint32 frame = 0; frame < 50; ++frame) {
        // 목표가 등 뒤를 왼쪽에서 오른쪽으로 지나간다.
        step.target.location.y = 150.0 - 8.0 * frame;
        (void)scene.Play(static_cast<float>(frame) / 60.0f, static_cast<float>(frame + 1) / 60.0f);
        const double yaw = YawOf(scene);
        const double turn = Rotator<double>::NormalizeAxis(yaw - previous);
        isBehind = isBehind || math::Abs(step.state.turnToward) > 2.6;
        if (isBehind) {
            // 앞을 지나 되돌아오지 않는다.
            CHECK(math::Abs(step.state.turnToward) > 1.5);
        }

        CHECK(math::Abs(turn) < 45.0);
        previous = yaw;
    }

    // 180도를 넘어 같은 쪽으로 이어 돌았다.
    CHECK(isBehind && step.state.turnToward > math::DegreesToRadians(180.0));
}

// 상태를 복사해 되감고 다시 계산하면 비트까지 같다.
TEST(MotionWarpSteering_Repeatable) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = Steering(allocator, 80.0f);
    settings.separatesSideways = true;
    settings.sidewaysPace.endRatio = 0.6f;
    Scene scene;
    AddWalk(scene.animation);
    scene.AddWindow(0.0f, 1.0f, settings, Target, Yaw(30.0));
    scene.PlayInFrames(0.0f, 0.35f, 7);
    Scene again = scene;
    scene.PlayInFrames(0.35f, 0.9f, 11);
    again.PlayInFrames(0.35f, 0.9f, 11);
    CHECK(scene.MeshLocation() == again.MeshLocation() &&
          scene.ActorRotation() == again.ActorRotation());
}

} // namespace motion_warp_steering_tests_file
