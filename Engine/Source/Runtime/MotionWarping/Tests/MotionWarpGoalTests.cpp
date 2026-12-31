// 구간의 끝에서 메시가 있어야 할 자리의 시험이다(Docs/Design/MotionWarping 2.3절). 회전을 어떻게
// 맞추든 기준점이 목표에 놓이는지 본다.
#include "MotionWarpTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>

using namespace rocks;

namespace motion_warp_goal_tests_file {

using namespace rocks::motion_warp_test;

double Between(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

Vec3d RandomVector(RandomStream& random, double size) noexcept {
    return Vec3d(Between(random, -size, size), Between(random, -size, size),
                 Between(random, -size, size));
}

Quat RandomRotation(RandomStream& random) noexcept {
    return Quat(Rotator<double>(Between(random, -60.0, 60.0), Between(random, -180.0, 180.0),
                                Between(random, -60.0, 60.0))
                    .ToQuaternion());
}

// 기준점의 World 자리다. end는 구간의 끝이고, 메시가 그 자세로 옮겨 갔다고 본다.
Vec3d PlacedPoint(const Scene& scene, const MotionWarpEventSettings& settings, float end) noexcept {
    const Transform3f root = scene.animation.RootTransform(end);
    const Vec3d offset =
        Quatd(root.rotation)
            .UnrotateVector(Vec3d(settings.pointTransform.translation) - Vec3d(root.translation));
    const Transform3d mesh = scene.component.ToTransform3d();
    return mesh.translation + mesh.rotation.RotateVector(mesh.scale * offset);
}

double YawTo(const Vec3d& direction) noexcept {
    return math::RadiansToDegrees(math::Atan2(direction.y, direction.x));
}

// 방향을 맞추지 않거나, 목표를 바라보거나, 상한 때문에 방향에 닿지 못해도 기준점은 목표에 놓인다.
TEST(MotionWarp_PointsArriveWhateverTheTurn) {
    SystemAllocator allocator;
    RandomStream random(21);
    uint32 shortOfRotation = 0;
    for (uint32 round = 0; round < 4000; ++round) {
        Scene scene;
        scene.actor = Transform(Yaw(Between(random, -180.0, 180.0)), RandomVector(random, 1000.0),
                                Vec3d::One());
        const bool isLate = random.NextBool();
        // 축마다 다른 scale이면 도는 움직임의 길이가 나눈 수에 따라 달라, 남은 움직임을 정확히 뺄
        // 수 없다.
        const double size = Between(random, 0.5, 2.0);
        const Vec3d scale = isLate
                                ? Vec3d::Splat(size)
                                : Vec3d(size, Between(random, 0.5, 2.0), Between(random, 0.5, 2.0));
        scene.PlaceMesh(RandomVector(random, 40.0), Yaw(-90.0), scale);
        for (uint32 key = 0; key <= 10; ++key) {
            scene.animation.Add(
                static_cast<float>(key) * 0.1f, RandomVector(random, 60.0),
                Rotator<double>(Between(random, -20.0, 20.0), Between(random, -120.0, 120.0), 0.0));
        }

        MotionWarpEventSettings settings(allocator);
        settings.ignoreHeight = false;
        settings.warpRotation = round % 4 != 0;
        settings.rotationType =
            random.NextBool() ? MotionWarpRotationType::Target : MotionWarpRotationType::Facing;
        settings.rotationMethod = static_cast<MotionWarpRotationMethod>(random.NextUInt32Below(4));
        settings.rotationPace.endRatio = static_cast<float>(Between(random, 0.2, 1.0));
        settings.maxRotationRate = static_cast<float>(Between(random, 20.0, 400.0));
        settings.rotationOffset =
            Rotator<double>(Between(random, -30.0, 30.0), Between(random, -180.0, 180.0), 0.0);
        settings.pointSource = MotionWarpPointSource::Fixed;
        settings.pointTransform =
            Transform3f(RandomRotation(random), Vec3(RandomVector(random, 150.0)), Vec3::One());
        settings.arriveAtAnimationEnd = isLate;
        scene.translationScale = Between(random, 0.5, 2.0);
        const Vec3d target = scene.ActorLocation() + RandomVector(random, 400.0);
        const Quatd facing = Yaw(Between(random, -180.0, 180.0));
        const MotionWarpStep& step = scene.AddWindow(0.05f, 0.7f, settings, target, facing);
        scene.PlayInFrames(0.0f, 0.7f, random.NextUInt32Below(20) + 1);
        // 마지막에 적은 자리와 방향이 실제와 같다.
        REQUIRE(step.goal.HasValue());
        CHECK(Distance(step.goal->location, scene.MeshLocation()) < 0.01);
        CHECK(DegreesBetween(step.goal->rotation, scene.component.ToTransform3d().rotation) < 0.02);
        if (isLate) {
            scene.PlayInFrames(0.7f, 1.0f, 3);
        }

        CHECK(Distance(PlacedPoint(scene, settings, 0.7f), target) < 0.01);
        if (settings.warpRotation && settings.rotationType == MotionWarpRotationType::Target) {
            const Quatd root(scene.animation.RootTransform(0.7f).rotation);
            const Quatd point(settings.pointTransform.rotation);
            const Quatd placed =
                scene.component.ToTransform3d().rotation * root.Conjugate() * point * Yaw(90.0);
            const Quatd wanted = settings.rotationOffset.ToQuaternion() * facing;
            const bool arrives = DegreesBetween(placed, wanted) < 0.05;
            CHECK(arrives || settings.rotationMethod != MotionWarpRotationMethod::Slerp);
            shortOfRotation += arrives ? 0 : 1;
        }
    }

    CHECK(shortOfRotation > 200);
}

// 이동만 맞추는 구간도, 겹친 다른 구간이 돌린 방향으로 자리를 구한다.
TEST(MotionWarp_PointsFollowTheTurnOfAnotherWindow) {
    SystemAllocator allocator;
    MotionWarpEventSettings move(allocator);
    move.warpRotation = false;
    move.pointSource = MotionWarpPointSource::Fixed;
    move.pointTransform = Transform3f(Quat::Identity(), Vec3(160.0f, 20.0f, 0.0f), Vec3::One());
    MotionWarpEventSettings turn(allocator);
    turn.warpTranslation = false;
    const Vec3d target(300.0, 100.0, 0.0);
    // 회전하는 구간이 먼저 끝나거나, 함께 끝나거나, 늦게 끝난다.
    for (const float turnEnd : {0.6f, 0.8f, 1.0f}) {
        for (const uint32 frames : {1u, 9u}) {
            Scene scene;
            scene.animation.Add(0.0f, Vec3d());
            scene.animation.Add(0.8f, Vec3d(100.0, 0.0, 0.0), Rotator<double>(0.0, 25.0, 0.0));
            scene.animation.Add(1.0f, Vec3d(110.0, 0.0, 0.0), Rotator<double>(0.0, 50.0, 0.0));
            const MotionWarpStep& step = scene.AddWindow(0.0f, 0.8f, move, target);
            scene.AddWindow(0.1f, turnEnd, turn, Vec3d(), Yaw(-70.0));
            scene.PlayInFrames(0.0f, 0.2f, frames);
            REQUIRE(step.goal.HasValue());
            const Quatd expected = step.goal->rotation;
            scene.PlayInFrames(0.2f, 0.8f, frames);
            // 다 돌고 나면 미리 본 방향에 선다. 늦게 끝나는 회전은 도중이라 고르게 돌 때만 같다.
            CHECK(turnEnd > 0.8f || DegreesBetween(scene.ActorRotation(), expected) < 0.05);
            CHECK(Distance(PlacedPoint(scene, move, 0.8f), target) < 1.0e-2);
        }
    }

    // 멈춘 구간은 돌지 않는다. 그 방향으로 놓는다.
    Scene held;
    held.animation.Add(0.0f, Vec3d());
    held.animation.Add(0.8f, Vec3d(100.0, 0.0, 0.0), Rotator<double>(0.0, 25.0, 0.0));
    held.AddWindow(0.0f, 0.8f, move, target);
    held.AddWindow(0.0f, 0.8f, turn, Vec3d(), Yaw(-70.0)).target.mode = MotionWarpTargetMode::Hold;
    held.PlayInFrames(0.0f, 0.8f, 5);
    CHECK(Distance(PlacedPoint(held, move, 0.8f), target) < 1.0e-2);
    CHECK(DegreesBetween(held.ActorRotation(), Quatd::Identity()) < 1.0e-4);
}

// 기준점이 옆으로 떨어져 있으면, 설 자리를 바라보며 곧게 간다. 다가가도 방향이 바뀌지 않는다.
TEST(MotionWarp_FacingWalksStraightToTheSpot) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.rotationType = MotionWarpRotationType::Facing;
    settings.pointSource = MotionWarpPointSource::Fixed;
    settings.pointTransform = Transform3f(Quat::Identity(), Vec3(80.0f, 160.0f, 0.0f), Vec3::One());
    for (const double offset : {0.0, 90.0}) {
        for (const uint32 frames : {1u, 25u}) {
            settings.rotationOffset.yaw = offset;
            Scene scene;
            scene.PlaceMesh(Vec3d(), Yaw(-90.0));
            scene.animation.Add(0.0f, Vec3d());
            scene.animation.Add(1.0f, Vec3d(0.0, 100.0, 0.0));
            const Vec3d target(-300.0, 250.0, 0.0);
            scene.AddWindow(0.0f, 1.0f, settings, target);
            scene.PlayInFrames(0.0f, 1.0f, frames);
            CHECK(Distance(PlacedPoint(scene, settings, 1.0f), target) < 1.0e-2);
            CHECK(DegreesBetween(scene.ActorRotation(),
                                 Yaw(YawTo(scene.ActorLocation()) + offset)) < 0.02);
        }
    }

    // 기준점이 갈 거리보다 멀리 옆에 있으면 바라볼 방향이 없다. 처음 보던 쪽에 머문다.
    settings.warpTranslation = false;
    Scene close;
    close.actor = Transform(Yaw(30.0), Vec3d(), Vec3d::One());
    close.PlaceMesh(Vec3d(), Yaw(-90.0));
    close.animation.Add(0.0f, Vec3d(0.0, 100.0, 0.0));
    close.animation.Add(0.3f, Vec3d(0.0, 100.0, 0.0), Rotator<double>(0.0, 40.0, 0.0));
    close.animation.Add(1.0f, Vec3d(0.0, 100.0, 0.0), Rotator<double>(0.0, 45.0, 0.0));
    close.AddWindow(0.0f, 1.0f, settings, Vec3d(40.0, 0.0, 0.0));
    close.PlayInFrames(0.0f, 1.0f, 8);
    CHECK(DegreesBetween(close.ActorRotation(), Yaw(30.0)) < 0.02);
}

// 구간 뒤의 움직임까지 마쳤을 때 설 자리를 바라본다.
TEST(MotionWarp_FacingLooksPastTheRemainingMotion) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.rotationType = MotionWarpRotationType::Facing;
    settings.arriveAtAnimationEnd = true;
    Scene scene;
    scene.translationScale = 1.5;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(0.5f, Vec3d(60.0, 0.0, 0.0));
    // 남은 움직임이 목표까지의 거리보다 길다. 자리만 보면 뒤로 돌아선다.
    scene.animation.Add(1.0f, Vec3d(360.0, 0.0, 0.0));
    const Vec3d target(300.0, 100.0, 0.0);
    scene.AddWindow(0.0f, 0.5f, settings, target);
    scene.PlayInFrames(0.0f, 0.5f, 10);
    CHECK(DegreesBetween(scene.ActorRotation(), Yaw(YawTo(target))) < 0.02);
    scene.PlayInFrames(0.5f, 1.0f, 4);
    CHECK(Distance(scene.ActorLocation(), target) < 1.0e-2);
}

// 기울어진 방향으로 서도 Actor의 높이가 목표에 맞는다.
TEST(MotionWarp_ActorHeightUsesTheArrivedTilt) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.ignoreHeight = false;
    settings.alignFeet = false;
    Scene scene;
    scene.actor = Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 90.0), Vec3d::One());
    // 메시가 옆으로도 떨어져 있으면 기울기의 축이 높이에 드러난다.
    scene.PlaceMesh(Vec3d(30.0, 20.0, -90.0), Yaw(-90.0));
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(1.0f, Vec3d(0.0, 100.0, 50.0));
    const Quatd tilted = Rotator<double>(50.0, 20.0, 0.0).ToQuaternion();
    scene.AddWindow(0.0f, 1.0f, settings, Vec3d(100.0, 0.0, 200.0), tilted);
    scene.PlayInFrames(0.0f, 1.0f, 6);
    CHECK(DegreesBetween(scene.ActorRotation(), tilted) < 0.02);
    CHECK(math::Abs(scene.ActorLocation().z - 200.0) < 1.0e-2);
}

// 이동 컴포넌트가 높이를 쓰지 않으면 높이를 맞추지 않는다. 바깥에서 볼 자리에는 목표의 높이가 있다.
TEST(MotionWarp_UnusedHeightIsNotWarped) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.ignoreHeight = false;
    Scene scene;
    scene.appliesHeight = false;
    scene.animation.Add(0.0f, Vec3d());
    // 수평 이동은 없고 높이만 변한다. 높이를 재면 움직임을 따라 나눈다.
    scene.animation.Add(1.0f, Vec3d(0.0, 0.0, 80.0));
    MotionWarpStep& step =
        scene.AddWindow(0.2f, 1.0f, settings, Vec3d(100.0, 0.0, 300.0), Yaw(30.0));
    (void)scene.Play(0.0f, 0.1f);
    CHECK(!step.goal);
    (void)scene.Play(0.1f, 0.5f);
    CHECK(!step.state.followsMotion);
    REQUIRE(step.goal.HasValue());
    CHECK(Distance(step.goal->location, Vec3d(100.0, 0.0, 300.0)) < 1.0e-6);
    scene.PlayInFrames(0.5f, 1.0f, 4);
    CHECK(Distance(scene.ActorLocation(), Vec3d(100.0, 0.0, 80.0)) < 1.0e-2);
    step.target.exists = false;
    (void)scene.Play(0.3f, 0.4f);
    CHECK(!step.goal);
}

} // namespace motion_warp_goal_tests_file
