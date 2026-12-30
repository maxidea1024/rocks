// 이동을 목표에 맞추는 계산의 시험이다(Docs/Design/MotionWarping 3.3절).
#include "MotionWarpTestScene.h"

#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>

using namespace rocks;

namespace motion_warp_translation_tests_file {

using namespace rocks::motion_warp_test;

double Between(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

Vec3d RandomVector(RandomStream& random, double size) noexcept {
    return Vec3d(Between(random, -size, size), Between(random, -size, size),
                 Between(random, -size, size));
}

// UE FMotionWarping의 WarpTranslation이다(RootMotionModifier_SkewWarp.cpp:40–131). 이동 방향의
// 배율과 두 축의 기울임을 곱한 행렬로 계산한다. deltas는 남은 이동의 공간에서 잰다.
Vec3d UeWarpTranslation(const Vec3d& delta, const Vec3d& total, const Vec3d& target) noexcept {
    // 남은 이동의 방향을 x로 하는 직교축이다.
    const Vec3d forward = total * (1.0 / total.Length());
    const Vec3d hint = math::Abs(forward.z) > 0.9 ? Vec3d(1.0, 0.0, 0.0) : Vec3d(0.0, 0.0, 1.0);
    const Vec3d side = Cross(hint, forward);
    const Vec3d right = side * (1.0 / side.Length());
    const Vec3d up = Cross(forward, right);
    const auto toLocal = [&](const Vec3d& value) noexcept {
        return Vec3d(Dot(value, forward), Dot(value, right), Dot(value, up));
    };
    const Vec3d moved = toLocal(delta);
    const Vec3d wanted = toLocal(target);
    const double scale = wanted.x / total.Length();
    const double tangentY = wanted.y / wanted.x;
    const double tangentZ = wanted.z / wanted.x;
    // (x, y, z) × Scale × ShearXAlongY × ShearXAlongZ다(행벡터).
    const double x = moved.x * scale;
    return forward * x + right * (moved.y + x * tangentY) + up * (moved.z + x * tangentZ);
}

MotionWarpEventSettings TranslationOnly(Allocator& allocator, bool ignoreHeight) noexcept {
    MotionWarpEventSettings settings(allocator);
    settings.warpRotation = false;
    settings.ignoreHeight = ignoreHeight;
    return settings;
}

TEST(MotionWarp_TranslationMatchesUeSkewWarp) {
    SystemAllocator allocator;
    RandomStream random(7);
    uint32 compared = 0;
    for (uint32 round = 0; round < 4000; ++round) {
        const Vec3d first = RandomVector(random, 100.0);
        const Vec3d total = first + RandomVector(random, 100.0);
        const Vec3d target = RandomVector(random, 300.0);
        const double share = Dot(first, total) / total.LengthSquared();
        const double length = first.Length() + (total - first).Length();
        // UE 식의 비율이 0과 1 사이이고, 목표가 직각에 가깝지 않은 입력만 견준다.
        if (share < 0.0 || share > 1.0 || total.Length() < length * 0.3 ||
            math::Abs(Dot(target, total)) < target.Length() * total.Length() * 0.05) {
            continue;
        }

        Scene scene;
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(0.5f, first);
        scene.animation.Add(1.0f, total);
        const MotionWarpEventSettings settings = TranslationOnly(allocator, false);
        scene.AddWindow(0.0f, 1.0f, settings, target);
        const Vec3d warped(scene.Play(0.0f, 0.5f).translation);
        const Vec3d expected = UeWarpTranslation(first, total, target);
        CHECK(scene.Steps()[0].state.followsMotion);
        CHECK(Distance(warped, expected) < 1.0e-5 * (1.0 + expected.Length()));
        ++compared;
    }

    CHECK(compared > 1500);
}

// 어떤 애니메이션과 목표에서도 끝에서 닿고, 도중에 애니메이션의 경로에서 처음 오차보다 멀리
// 벗어나지 않는다.
TEST(MotionWarp_TranslationArrivesAndNeverStraysFar) {
    SystemAllocator allocator;
    RandomStream random(11);
    uint32 followed = 0;
    uint32 eased = 0;
    for (uint32 round = 0; round < 3000; ++round) {
        Scene scene;
        Scene plain;
        const double spread = round % 3 == 0 ? 5.0 : 120.0;
        for (uint32 key = 0; key <= 6; ++key) {
            // 셋에 하나는 앞으로 나아간다.
            const Vec3d along(round % 3 == 2 ? 100.0 * key : 0.0, 0.0, 0.0);
            const Vec3d position = key == 0 ? Vec3d() : along + RandomVector(random, spread);
            // 셋에 하나는 처음 자리로 돌아온다.
            const Vec3d placed = key == 6 && round % 3 == 1 ? Vec3d(0.3, 0.0, 0.0) : position;
            const Rotator<double> turn(0.0, Between(random, -90.0, 90.0), 0.0);
            scene.animation.Add(static_cast<float>(key) / 6.0f, placed, turn);
            plain.animation.Add(static_cast<float>(key) / 6.0f, placed, turn);
        }

        const Quatd mesh = Yaw(-90.0);
        const Vec3d scale = Vec3d(1.0, 1.0, 1.0) * Between(random, 0.5, 2.0);
        scene.PlaceMesh(Vec3d(0.0, 0.0, -90.0), mesh, scale);
        plain.PlaceMesh(Vec3d(0.0, 0.0, -90.0), mesh, scale);
        const MotionWarpEventSettings settings = TranslationOnly(allocator, false);
        const Vec3d target = RandomVector(random, 400.0);
        scene.AddWindow(0.0f, 1.0f, settings, target);
        const uint32 frames = random.NextUInt32Below(50) + 1;
        // 고치지 않으면 어디서 끝나는지로 처음 오차를 구한다.
        Scene whole = plain;
        (void)whole.Play(0.0f, 1.0f);
        double error = Distance(target, whole.MeshLocation());
        const double slack = 1.0e-2;
        for (uint32 frame = 0; frame < frames; ++frame) {
            const float begin = static_cast<float>(frame) / static_cast<float>(frames);
            const float end = frame + 1 == frames
                                  ? 1.0f
                                  : static_cast<float>(frame + 1) / static_cast<float>(frames);
            const Vec3d before = scene.MeshLocation();
            const Vec3d plainBefore = plain.MeshLocation();
            (void)scene.Play(begin, end);
            (void)plain.Play(begin, end);
            const double step = Distance(scene.MeshLocation(), before);
            const double plainStep = Distance(plain.MeshLocation(), plainBefore);
            CHECK(step <= plainStep + error + slack);
            // 남은 애니메이션을 그대로 재생하면 남을 오차다. 늘지 않는다.
            const Vec3d offset = scene.MeshLocation() - plain.MeshLocation();
            const double left = Distance(target, whole.MeshLocation() + offset);
            CHECK(left <= error + slack);
            error = left;
            if (frame == 0 && frames > 1) {
                followed += scene.Steps()[0].state.followsMotion ? 1 : 0;
                eased += scene.Steps()[0].state.followsMotion ? 0 : 1;
            }
        }

        CHECK(Distance(scene.MeshLocation(), target) < 1.0e-2);
        CHECK(scene.events.Began(0) && scene.events.Ended(0, MotionWarpWindowEnd::Reached));
    }

    CHECK(followed > 500 && eased > 500);
}

// 앞으로 50cm 갔다가 돌아오는 동작이다. UE의 식은 도중에 몇십 미터까지 간다.
TEST(MotionWarp_BackAndForthMotionStaysNear) {
    SystemAllocator allocator;
    for (const double net : {0.0, 1.0}) {
        Scene scene;
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(0.5f, Vec3d(50.0, 0.0, 0.0));
        scene.animation.Add(1.0f, Vec3d(net, 0.0, 0.0));
        const MotionWarpEventSettings settings = TranslationOnly(allocator, true);
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(100.0, 0.0, 0.0));
        double farthest = 0.0;
        for (uint32 frame = 0; frame < 30; ++frame) {
            const Vec3d before = scene.ActorLocation();
            (void)scene.Play(static_cast<float>(frame) / 30.0f,
                             static_cast<float>(frame + 1) / 30.0f);
            farthest = math::Max(farthest, scene.ActorLocation().Length());
            CHECK(Distance(scene.ActorLocation(), before) < 9.0);
        }

        CHECK(!scene.Steps()[0].state.followsMotion && farthest < 110.0);
        CHECK(Distance(scene.ActorLocation(), Vec3d(100.0, 0.0, 0.0)) < 1.0e-3);
    }
}

// 한 바퀴 도는 동작은 걸음마다 앞으로 가도 제자리로 돌아온다. 도는 것까지 넣어 재야 안다.
TEST(MotionWarp_CirclingMotionMovesAlongTheCurve) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = TranslationOnly(allocator, true);
    for (const double turn : {0.0, 45.0}) {
        Scene scene;
        Vec3d position;
        for (uint32 key = 0; key <= 8; ++key) {
            scene.animation.Add(static_cast<float>(key) / 8.0f, position,
                                Rotator<double>(0.0, turn * key, 0.0));
            position = position + Yaw(turn * key).RotateVector(Vec3d(40.0, 0.0, 0.0));
        }

        const Vec3d target(200.0, 100.0, 0.0);
        scene.AddWindow(0.0f, 1.0f, settings, target);
        scene.PlayInFrames(0.0f, 0.5f, 6);
        CHECK(scene.Steps()[0].state.followsMotion == (turn == 0.0));
        scene.PlayInFrames(0.5f, 1.0f, 6);
        CHECK(Distance(scene.ActorLocation(), target) < 1.0e-2);
    }
}

TEST(MotionWarp_StandingAnimationMovesAlongTheCurve) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = TranslationOnly(allocator, true);
    const Vec3d target(0.0, 200.0, 70.0);
    for (const BlendEasing easing :
         {BlendEasing::Linear, BlendEasing::Hermite, BlendEasing::Custom}) {
        settings.addedTranslationEasing = easing;
        if (easing == BlendEasing::Custom) {
            REQUIRE(settings.addedTranslationCurve.TryAddKey(0.0f, 0.0f));
            REQUIRE(settings.addedTranslationCurve.TryAddKey(0.5f, 0.8f));
            REQUIRE(settings.addedTranslationCurve.TryAddKey(1.0f, 1.0f));
        }

        Scene scene;
        scene.animation.Add(0.0f, Vec3d(3.0, 4.0, 5.0));
        scene.AddWindow(0.25f, 0.75f, settings, target);
        for (uint32 frame = 0; frame < 16; ++frame) {
            const float end = static_cast<float>(frame + 1) / 16.0f;
            (void)scene.Play(static_cast<float>(frame) / 16.0f, end);
            const float passed = math::Clamp((end - 0.25f) / 0.5f, 0.0f, 1.0f);
            const double share =
                double{EvaluateBlendEasing(easing, passed, &settings.addedTranslationCurve)};
            // 높이는 애니메이션 그대로라 움직이지 않는다.
            CHECK(Distance(scene.ActorLocation(), Vec3d(0.0, 200.0 * share, 0.0)) < 1.0e-3);
        }
    }
}

TEST(MotionWarp_JumpingInPlaceReachesTheTargetAndKeepsItsHeight) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = TranslationOnly(allocator, true);
    // 중력이 기울어도 같다. 높이는 up의 방향이다.
    for (const Vec3d& up : {Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.6, 0.8)}) {
        Scene scene;
        scene.up = up;
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(0.4f, up * 80.0);
        scene.animation.Add(1.0f, up * 30.0);
        const Vec3d aside(150.0, 0.0, 0.0);
        scene.AddWindow(0.0f, 1.0f, settings, aside + up * 500.0);
        scene.PlayInFrames(0.0f, 0.4f, 9);
        CHECK(math::Abs(Dot(scene.ActorLocation(), up) - 80.0) < 1.0e-3);
        scene.PlayInFrames(0.4f, 1.0f, 13);
        CHECK(Distance(scene.ActorLocation(), aside + up * 30.0) < 1.0e-3);
    }

    // 높이를 맞추면 목표의 높이에 닿는다.
    const MotionWarpEventSettings vault = TranslationOnly(allocator, false);
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(1.0f, Vec3d(100.0, 0.0, 100.0));
    scene.AddWindow(0.0f, 1.0f, vault, Vec3d(140.0, 0.0, 120.0));
    scene.PlayInFrames(0.0f, 1.0f, 20);
    CHECK(Distance(scene.ActorLocation(), Vec3d(140.0, 0.0, 120.0)) < 1.0e-3);
}

// 애니메이션이 구간의 끝보다 먼저 멈춰도 움직이는 목표를 끝까지 따라간다.
TEST(MotionWarp_KeepsFollowingAfterTheAnimationStops) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = TranslationOnly(allocator, true);
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(0.8f, Vec3d(100.0, 0.0, 0.0));
    MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Vec3d());
    step.target.follows = true;
    for (uint32 frame = 0; frame < 30; ++frame) {
        step.target.location = Vec3d(140.0 + 2.0 * frame, 0.0, 0.0);
        const Vec3d before = scene.ActorLocation();
        (void)scene.Play(static_cast<float>(frame) / 30.0f, static_cast<float>(frame + 1) / 30.0f);
        CHECK(Distance(scene.ActorLocation(), before) < 15.0);
    }

    CHECK(Distance(scene.ActorLocation(), step.target.location) < 1.0e-3);
}

TEST(MotionWarp_SpeedLimitCutsTheStep) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = TranslationOnly(allocator, true);
    settings.maxSpeedRatio = 1.5f;
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(1.0f, Vec3d(100.0, 0.0, 40.0));
    scene.AddWindow(0.0f, 1.0f, settings, Vec3d(400.0, 0.0, 0.0));
    const Transform3f motion = scene.Play(0.0f, 0.1f);
    // 높이는 재지 않고 자르지도 않는다.
    CHECK(math::Abs(motion.translation.x - 15.0f) < 1.0e-3f);
    CHECK(math::Abs(motion.translation.z - 4.0f) < 1.0e-3f);
    scene.PlayInFrames(0.1f, 1.0f, 12);
    CHECK(math::Abs(scene.ActorLocation().x - 150.0) < 1.0e-2);

    // 상한을 조금만 넘어도 자른다.
    Scene close;
    close.animation.Add(0.0f, Vec3d());
    close.animation.Add(1.0f, Vec3d(100.0, 0.0, 0.0));
    close.AddWindow(0.0f, 1.0f, settings, Vec3d(160.0, 0.0, 0.0));
    CHECK(math::Abs(close.Play(0.0f, 0.1f).translation.x - 15.0f) < 1.0e-3f);

    // 느려지는 쪽은 자르지 않는다.
    Scene shorter;
    shorter.animation.Add(0.0f, Vec3d());
    shorter.animation.Add(1.0f, Vec3d(100.0, 0.0, 0.0));
    shorter.AddWindow(0.0f, 1.0f, settings, Vec3d(20.0, 0.0, 0.0));
    shorter.PlayInFrames(0.0f, 1.0f, 12);
    CHECK(math::Abs(shorter.ActorLocation().x - 20.0) < 1.0e-3);
}

TEST(MotionWarp_ScaledAndTiltedMeshesArrive) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = TranslationOnly(allocator, false);
    RandomStream random(3);
    for (uint32 round = 0; round < 200; ++round) {
        Scene scene;
        scene.actor = Transform(
            Rotator<double>(Between(random, -60, 60), Between(random, -180, 180), 0).ToQuaternion(),
            RandomVector(random, 100000.0), Vec3d::One());
        const Vec3d scale(Between(random, 0.3, 3.0), Between(random, 0.3, 3.0),
                          Between(random, 0.3, 3.0));
        scene.PlaceMesh(RandomVector(random, 50.0), Yaw(-90.0), scale);
        for (uint32 key = 0; key < 5; ++key) {
            scene.animation.Add(static_cast<float>(key) * 0.25f, RandomVector(random, 80.0),
                                Rotator<double>(0.0, Between(random, -90, 90), 0.0));
        }

        const Vec3d target = scene.MeshLocation() + RandomVector(random, 300.0);
        scene.AddWindow(0.1f, 0.9f, settings, target);
        scene.PlayInFrames(0.0f, 0.9f, random.NextUInt32Below(20) + 1);
        CHECK(Distance(scene.MeshLocation(), target) < 0.05);
    }
}

// 속도 제한은 애니메이션이 멈춘 조각에서 움직이지 않게 하고, 곡선을 따라가는 구간에는 쓰지 않는다.
TEST(MotionWarp_SpeedLimitNeedsAnimatedMotion) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = TranslationOnly(allocator, true);
    settings.maxSpeedRatio = 2.0f;
    Scene stopping;
    stopping.animation.Add(0.0f, Vec3d());
    stopping.animation.Add(0.5f, Vec3d(100.0, 0.0, 0.0));
    stopping.AddWindow(0.0f, 1.0f, settings, Vec3d(500.0, 0.0, 0.0));
    stopping.PlayInFrames(0.0f, 0.5f, 5);
    CHECK(math::Abs(stopping.ActorLocation().x - 200.0) < 1.0e-2);
    stopping.PlayInFrames(0.5f, 1.0f, 5);
    CHECK(math::Abs(stopping.ActorLocation().x - 200.0) < 1.0e-2);

    Scene standing;
    standing.animation.Add(0.0f, Vec3d());
    standing.AddWindow(0.0f, 1.0f, settings, Vec3d(500.0, 0.0, 0.0));
    standing.PlayInFrames(0.0f, 1.0f, 5);
    CHECK(math::Abs(standing.ActorLocation().x - 500.0) < 1.0e-2);
}

// 회전도 맞추면 남은 이동의 방향이 함께 돌아 오차가 다시 생긴다. 그래도 처음 오차에, 남은 길이만큼
// 돈 호를 더한 것보다 멀리 벗어나지 않고 끝에서 닿는다.
TEST(MotionWarp_TurningWhileMovingStaysBounded) {
    SystemAllocator allocator;
    RandomStream random(31);
    for (uint32 round = 0; round < 1500; ++round) {
        Scene scene;
        double length = 0.0;
        Vec3d last;
        for (uint32 key = 0; key <= 6; ++key) {
            const Vec3d position =
                key == 0 ? Vec3d() : Vec3d(50.0 * key, 0.0, 0.0) + RandomVector(random, 60.0);
            scene.animation.Add(static_cast<float>(key) / 6.0f, position);
            length += Distance(position, last);
            last = position;
        }

        MotionWarpEventSettings settings(allocator);
        settings.ignoreHeight = false;
        const Vec3d target = RandomVector(random, 400.0);
        const double turn = Between(random, -180.0, 180.0);
        scene.AddWindow(0.0f, 1.0f, settings, target, Yaw(turn));
        const double bound =
            Distance(target, last) + length * math::DegreesToRadians(math::Abs(turn));
        const uint32 frames = random.NextUInt32Below(40) + 1;
        for (uint32 frame = 0; frame < frames; ++frame) {
            const float end = frame + 1 == frames
                                  ? 1.0f
                                  : static_cast<float>(frame + 1) / static_cast<float>(frames);
            (void)scene.Play(static_cast<float>(frame) / static_cast<float>(frames), end);
            const Vec3d left(scene.animation.ExtractMotion(end, 1.0f).translation);
            const Vec3d plain = scene.ActorLocation() + scene.ActorRotation().RotateVector(left);
            CHECK(Distance(target, plain) <= bound + 1.0e-2);
        }

        CHECK(Distance(scene.ActorLocation(), target) < 1.0e-2);
        CHECK(DegreesBetween(scene.ActorRotation(), Yaw(turn)) < 0.02);
    }
}

// 도중에 벽에 막혀도 남은 거리를 남은 시간에 나눠 닿는다.
TEST(MotionWarp_RecoversAfterBeingBlocked) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = TranslationOnly(allocator, true);
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(1.0f, Vec3d(100.0, 0.0, 0.0));
    const Vec3d target(160.0, 30.0, 0.0);
    scene.AddWindow(0.0f, 1.0f, settings, target);
    scene.PlayInFrames(0.0f, 0.4f, 8);
    const Vec3d blocked = scene.ActorLocation();
    for (uint32 frame = 8; frame < 14; ++frame) {
        (void)scene.Play(static_cast<float>(frame) * 0.05f, static_cast<float>(frame + 1) * 0.05f);
        scene.actor = Transform(scene.ActorRotation(), blocked, Vec3d::One());
        scene.component = scene.actor;
    }

    scene.PlayInFrames(0.7f, 1.0f, 6);
    CHECK(Distance(scene.ActorLocation(), target) < 1.0e-2);
}

} // namespace motion_warp_translation_tests_file
