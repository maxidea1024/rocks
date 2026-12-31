// 방향을 목표에 맞추는 계산과 목표의 자리를 구하는
// 시험이다(Docs/Design/MotionWarping 2.3절, 3.4절).
#include "MotionWarpTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Text/NamePool.h>

using namespace rocks;

namespace motion_warp_rotation_tests_file {

using namespace rocks::motion_warp_test;

double Between(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

MotionWarpEventSettings RotationOnly(Allocator& allocator,
                                     MotionWarpRotationMethod method) noexcept {
    MotionWarpEventSettings settings(allocator);
    settings.warpTranslation = false;
    settings.rotationMethod = method;
    return settings;
}

// UE URootMotionModifier_Warp::WarpRotation이다(RootMotionModifier.cpp:550–622). total은 구간의
// 끝까지 남은 애니메이션 회전, target은 남은 시간에 돌아야 할 회전, seconds는 조각의 길이다.
Quatd UeWarpRotation(MotionWarpRotationMethod method, const Quatd& delta, const Quatd& total,
                     const Quatd& target, double seconds, double left, double rate) noexcept {
    using Angles = Rotator<double>;
    if (method == MotionWarpRotationMethod::Scale) {
        const auto from = Angles::TryFromQuaternion(total);
        const auto to = Angles::TryFromQuaternion(target);
        auto moved = Angles::TryFromQuaternion(delta);
        CHECK(from && to && moved);
        const auto scale = [](double rest, double wanted) noexcept {
            return (rest + Angles::NormalizeAxis(wanted - rest)) / rest;
        };
        const double limit = rate * seconds;
        Angles scaled = moved.Value();
        scaled.yaw =
            math::Clamp(scaled.yaw * scale(from.Value().yaw, to.Value().yaw), -limit, limit);
        scaled.pitch =
            math::Clamp(scaled.pitch * scale(from.Value().pitch, to.Value().pitch), -limit, limit);
        return scaled.ToQuaternion();
    }

    Quatd turned = Slerp(total, target, math::Clamp(seconds / left, 0.0, 1.0));
    if (method != MotionWarpRotationMethod::Slerp) {
        const double allowed = math::DegreesToRadians(seconds * rate);
        const bool isConstant = method == MotionWarpRotationMethod::ConstantRate;
        if (isConstant && AngularDistance(total, target) <= allowed) {
            turned = target;
        } else if (isConstant || AngularDistance(total, turned) > allowed) {
            const Vec3d cross = Cross(total.GetAxisX(), target.GetAxisX());
            turned =
                Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), cross.z > 0.0 ? allowed : -allowed);
        }
    }

    return turned * total.Conjugate() * delta;
}

double YawOf(const Quatd& rotation) noexcept {
    const auto rotator = Rotator<double>::TryFromQuaternion(rotation);
    CHECK(rotator);
    return rotator.Value().yaw;
}

// 메시가 Actor에 대해 돌아 있어도 Actor가 목표의 방향을 본다. 이동도 함께 맞춘다.
TEST(MotionWarp_ActorEndsAtTheTargetPose) {
    SystemAllocator allocator;
    RandomStream random(5);
    for (uint32 round = 0; round < 1500; ++round) {
        Scene scene;
        scene.actor = Transform(Yaw(Between(random, -180.0, 180.0)),
                                Vec3d(Between(random, -1000.0, 1000.0), 300.0, 88.0), Vec3d::One());
        const double size = Between(random, 0.5, 2.0);
        const Vec3d offset(0.0, 0.0, -88.0);
        scene.PlaceMesh(offset, Yaw(-90.0), Vec3d::Splat(size));
        for (uint32 key = 0; key < 6; ++key) {
            scene.animation.Add(
                static_cast<float>(key) * 0.2f,
                Vec3d(Between(random, -20.0, 20.0), 40.0 * key, Between(random, -10.0, 10.0)),
                Rotator<double>(0.0, Between(random, -120.0, 120.0), 0.0));
        }

        MotionWarpEventSettings settings(allocator);
        settings.ignoreHeight = false;
        settings.rotationPace.endRatio = static_cast<float>(Between(random, 0.2, 1.0));
        settings.rotationOffset.yaw = Between(random, -180.0, 180.0);
        const Vec3d target =
            scene.ActorLocation() +
            Vec3d(Between(random, -300.0, 300.0), Between(random, -300.0, 300.0), -88.0 + 20.0);
        const Quatd facing = Yaw(Between(random, -180.0, 180.0));
        scene.AddWindow(0.1f, 0.9f, settings, target, facing);
        scene.PlayInFrames(0.0f, 0.9f, random.NextUInt32Below(40) + 1);
        CHECK(Distance(scene.MeshLocation(), target) < 1.0e-2);
        const Quatd wanted = settings.rotationOffset.ToQuaternion() * facing;
        CHECK(DegreesBetween(scene.ActorRotation(), wanted) < 0.02);
    }
}

// 뜻을 다르게 하지 않은 입력에서는 네 방법 모두 UE와 같다.
TEST(MotionWarp_RotationMatchesUe) {
    SystemAllocator allocator;
    RandomStream random(17);
    uint32 compared[4] = {};
    for (uint32 round = 0; round < 12000; ++round) {
        const uint32 index = round % 4;
        const auto method = static_cast<MotionWarpRotationMethod>(index);
        // 속도를 제한하는 두 방법은 애니메이션이 돌지 않고 수평으로만 돌 때 같다.
        const bool isLimited = method == MotionWarpRotationMethod::ClampedSlerp ||
                               method == MotionWarpRotationMethod::ConstantRate;
        const double turn = isLimited ? 0.0 : 1.0;
        const Rotator<double> half(turn * Between(random, -40.0, 40.0),
                                   turn * Between(random, -80.0, 80.0), 0.0);
        const Rotator<double> total(turn * Between(random, -40.0, 40.0),
                                    turn * Between(random, -80.0, 80.0), 0.0);
        const Rotator<double> wanted(turn * Between(random, -40.0, 40.0),
                                     Between(random, -170.0, 170.0), 0.0);
        const auto isShare = [](double part, double whole) noexcept {
            return math::Abs(whole) > 1.0 && part / whole > 0.0 && part / whole < 1.0;
        };
        if (method == MotionWarpRotationMethod::Scale &&
            !(isShare(half.yaw, total.yaw) && isShare(half.pitch, total.pitch))) {
            continue;
        }

        Scene scene;
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(0.4f, Vec3d(), half);
        scene.animation.Add(1.0f, Vec3d(), total);
        MotionWarpEventSettings settings = RotationOnly(allocator, method);
        settings.maxRotationRate = static_cast<float>(Between(random, 10.0, 300.0));
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), wanted.ToQuaternion());
        const Quatd warped(scene.Play(0.0f, 0.4f).rotation);
        const Quatd expected =
            UeWarpRotation(method, half.ToQuaternion(), total.ToQuaternion(), wanted.ToQuaternion(),
                           double{0.4f}, 1.0, double{settings.maxRotationRate});
        CHECK(DegreesBetween(warped, expected) < 1.0e-3);
        ++compared[index];
    }

    for (const uint32 count : compared) {
        CHECK(count > 100);
    }
}

TEST(MotionWarp_SlerpSpreadsTheTurnEvenly) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = RotationOnly(allocator, MotionWarpRotationMethod::Slerp);
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(80.0));
    scene.PlayInFrames(0.0f, 0.25f, 5);
    CHECK(math::Abs(YawOf(scene.ActorRotation()) - 20.0) < 1.0e-2);
    scene.PlayInFrames(0.25f, 0.5f, 1);
    CHECK(math::Abs(YawOf(scene.ActorRotation()) - 40.0) < 1.0e-2);

    // 비율이 0.5면 구간의 절반에서 마치고 그대로 있다. 한 번에 지나가도 같다.
    settings.rotationPace.endRatio = 0.5f;
    for (const uint32 frames : {1u, 7u, 40u}) {
        Scene half;
        half.animation.Add(0.0f, Vec3d());
        half.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(80.0));
        half.PlayInFrames(0.0f, 0.25f, frames);
        CHECK(math::Abs(YawOf(half.ActorRotation()) - 40.0) < 1.0e-2);
        half.PlayInFrames(0.25f, 0.55f, frames);
        CHECK(math::Abs(YawOf(half.ActorRotation()) - 80.0) < 1.0e-2);
        half.PlayInFrames(0.55f, 1.0f, frames);
        CHECK(math::Abs(YawOf(half.ActorRotation()) - 80.0) < 1.0e-2);
    }

    // 목표를 늦게 주면 그때부터 남은 구간의 절반에 나눈다.
    Scene late;
    late.animation.Add(0.0f, Vec3d());
    MotionWarpStep& step = late.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(80.0));
    step.target.exists = false;
    late.PlayInFrames(0.0f, 0.6f, 6);
    CHECK(math::Abs(YawOf(late.ActorRotation())) < 1.0e-6);
    step.target.exists = true;
    late.PlayInFrames(0.6f, 0.7f, 1);
    CHECK(math::Abs(YawOf(late.ActorRotation()) - 40.0) < 1.0e-2);
    late.PlayInFrames(0.7f, 0.8f, 3);
    CHECK(math::Abs(YawOf(late.ActorRotation()) - 80.0) < 1.0e-2);
}

// 회전을 마친 뒤에 목표의 방향만 바뀌면 남은 구간에서 다시 나눈다. 한 프레임에 돌지 않는다.
TEST(MotionWarp_TargetTurnRestartsTheWarp) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = RotationOnly(allocator, MotionWarpRotationMethod::Slerp);
    settings.rotationPace.endRatio = 0.5f;
    for (const bool follows : {false, true}) {
        Scene scene;
        scene.animation.Add(0.0f, Vec3d());
        MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(20.0));
        step.target.follows = follows;
        scene.PlayInFrames(0.0f, 0.6f, 6);
        CHECK(math::Abs(YawOf(scene.ActorRotation()) - 20.0) < 1.0e-2);
        // 조금 도는 것은 다시 시작할 만큼이 아니다.
        step.target.rotation = Yaw(20.9);
        (void)scene.Play(0.6f, 0.7f);
        CHECK(step.state.startedAt == 0.0f);
        CHECK(math::Abs(YawOf(scene.ActorRotation()) - 20.9) < 1.0e-2);
        step.target.rotation = Yaw(80.9);
        (void)scene.Play(0.7f, 0.775f);
        // 따라가는 목표는 늘 곧바로 향한다.
        const double expected = follows ? 80.9 : 50.9;
        CHECK(math::Abs(YawOf(scene.ActorRotation()) - expected) < 1.0e-2);
        (void)scene.Play(0.775f, 1.0f);
        CHECK(math::Abs(YawOf(scene.ActorRotation()) - 80.9) < 1.0e-2);
    }
}

// 정반대를 보는 목표에도 어느 한쪽으로 고르게 돌아 닿는다.
TEST(MotionWarp_OppositeTargetsAreReached) {
    SystemAllocator allocator;
    for (const MotionWarpRotationMethod method :
         {MotionWarpRotationMethod::Slerp, MotionWarpRotationMethod::ClampedSlerp,
          MotionWarpRotationMethod::ConstantRate}) {
        MotionWarpEventSettings settings = RotationOnly(allocator, method);
        settings.maxRotationRate = 181.0f;
        Scene scene;
        scene.animation.Add(0.0f, Vec3d());
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(180.0));
        scene.PlayInFrames(0.0f, 0.5f, 5);
        CHECK(math::Abs(DegreesBetween(scene.ActorRotation(), Yaw(180.0)) - 90.0) < 1.0);
        scene.PlayInFrames(0.5f, 1.0f, 5);
        CHECK(DegreesBetween(scene.ActorRotation(), Yaw(180.0)) < 0.02);
    }
}

// 회전을 마치는 자리에서 나누므로, 한 프레임에 지나가도 그 뒤의 이동은 마친 방향으로 간다.
TEST(MotionWarp_MotionAfterTheTurnUsesTheNewDirection) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = RotationOnly(allocator, MotionWarpRotationMethod::Slerp);
    settings.rotationPace.endRatio = 0.5f;
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(1.0f, Vec3d(100.0, 0.0, 0.0));
    scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(90.0));
    (void)scene.Play(0.0f, 1.0f);
    CHECK(Distance(scene.ActorLocation(), Vec3d(50.0, 50.0, 0.0)) < 1.0e-3);
}

// 상한은 애니메이션의 회전에 더해 도는 양에 걸린다.
TEST(MotionWarp_RateLimitsTheAddedTurn) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings =
        RotationOnly(allocator, MotionWarpRotationMethod::ConstantRate);
    settings.maxRotationRate = 90.0f;
    for (const MotionWarpRotationMethod method :
         {MotionWarpRotationMethod::ConstantRate, MotionWarpRotationMethod::ClampedSlerp}) {
        settings.rotationMethod = method;
        Scene scene;
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(1.0f, Vec3d(), Rotator<double>(0.0, -40.0, 0.0));
        // 애니메이션은 왼쪽으로 40도 돌고 목표는 오른쪽 20도다. 60도를 더 돌면 된다.
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(20.0));
        scene.PlayInFrames(0.0f, 0.5f, 10);
        const double added = method == MotionWarpRotationMethod::ConstantRate ? 45.0 : 30.0;
        CHECK(math::Abs(YawOf(scene.ActorRotation()) - (added - 20.0)) < 0.02);
        scene.PlayInFrames(0.5f, 1.0f, 10);
        CHECK(math::Abs(YawOf(scene.ActorRotation()) - 20.0) < 0.02);

        // 상한이 모자라면 돌 수 있는 만큼만 돈다. 기울이는 축으로도 같다.
        Scene limited;
        limited.animation.Add(0.0f, Vec3d());
        const Quatd up = Rotator<double>(85.0, 0.0, 0.0).ToQuaternion();
        settings.maxRotationRate = 30.0f;
        limited.AddWindow(0.0f, 1.0f, settings, Vec3d(), up);
        limited.PlayInFrames(0.0f, 1.0f, 20);
        CHECK(math::Abs(DegreesBetween(limited.ActorRotation(), up) - 55.0) < 0.05);
        settings.maxRotationRate = 90.0f;
    }
}

TEST(MotionWarp_ScaleMultipliesTheAnimatedTurn) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = RotationOnly(allocator, MotionWarpRotationMethod::Scale);
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(0.5f, Vec3d(), Rotator<double>(0.0, 30.0, 0.0));
    scene.animation.Add(1.0f, Vec3d(), Rotator<double>(0.0, 60.0, 0.0));
    scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(90.0));
    scene.PlayInFrames(0.0f, 0.5f, 5);
    CHECK(math::Abs(YawOf(scene.ActorRotation()) - 45.0) < 1.0e-2);
    scene.PlayInFrames(0.5f, 1.0f, 5);
    CHECK(math::Abs(YawOf(scene.ActorRotation()) - 90.0) < 1.0e-2);

    // 170도에서 −170도로 가는 짧은 쪽은 20도 더 도는 쪽이다.
    Scene across;
    across.animation.Add(0.0f, Vec3d());
    across.animation.Add(1.0f, Vec3d(), Rotator<double>(0.0, 170.0, 0.0));
    across.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(-170.0));
    across.PlayInFrames(0.0f, 0.5f, 1);
    CHECK(math::Abs(YawOf(across.ActorRotation()) - 95.0) < 1.0e-2);
    across.PlayInFrames(0.5f, 1.0f, 1);
    CHECK(DegreesBetween(across.ActorRotation(), Yaw(-170.0)) < 1.0e-2);

    // 돌지 않는 애니메이션에는 곱할 것이 없다.
    Scene still;
    still.animation.Add(0.0f, Vec3d());
    still.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(90.0));
    still.PlayInFrames(0.0f, 1.0f, 4);
    CHECK(math::Abs(YawOf(still.ActorRotation())) < 1.0e-6);

    settings.maxRotationRate = 45.0f;
    Scene limited;
    limited.animation.Add(0.0f, Vec3d());
    limited.animation.Add(1.0f, Vec3d(), Rotator<double>(0.0, -60.0, 0.0));
    limited.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(-90.0));
    limited.PlayInFrames(0.0f, 1.0f, 4);
    CHECK(math::Abs(YawOf(limited.ActorRotation()) + 45.0) < 1.0e-2);
}

// 돌았다가 거의 돌아오는 애니메이션에서도 남은 차이보다 크게 벗어나지 않는다.
TEST(MotionWarp_ScaleStaysNearWhenTheTurnComesBack) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings =
        RotationOnly(allocator, MotionWarpRotationMethod::Scale);
    for (const double net : {0.0, 0.5, -0.5}) {
        Scene scene;
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(0.5f, Vec3d(), Rotator<double>(0.0, 60.0, 0.0));
        scene.animation.Add(1.0f, Vec3d(), Rotator<double>(0.0, net, 0.0));
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(30.0));
        for (uint32 frame = 0; frame < 30; ++frame) {
            (void)scene.Play(static_cast<float>(frame) / 30.0f,
                             static_cast<float>(frame + 1) / 30.0f);
            const double yaw = YawOf(scene.ActorRotation());
            CHECK(yaw > -0.1 && yaw < 90.1);
        }

        CHECK(math::Abs(YawOf(scene.ActorRotation()) - 30.0) < 1.0e-2);
    }

    // 도는 축에만 배율을 곱한다. 거의 돌지 않는 축은 그대로다.
    Scene pitching;
    pitching.animation.Add(0.0f, Vec3d());
    pitching.animation.Add(1.0f, Vec3d(), Rotator<double>(20.0, 5.0e-4, 0.0));
    pitching.AddWindow(0.0f, 1.0f, settings, Vec3d(),
                       Rotator<double>(35.0, 40.0, 0.0).ToQuaternion());
    pitching.PlayInFrames(0.0f, 1.0f, 1);
    const auto turned = Rotator<double>::TryFromQuaternion(pitching.ActorRotation());
    REQUIRE(turned);
    CHECK(math::Abs(turned.Value().pitch - 35.0) < 1.0e-2);
    CHECK(math::Abs(turned.Value().yaw) < 1.0e-2);
}

TEST(MotionWarp_FacingLooksAtTheTarget) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = RotationOnly(allocator, MotionWarpRotationMethod::Slerp);
    settings.rotationType = MotionWarpRotationType::Facing;
    Scene scene;
    scene.PlaceMesh(Vec3d(0.0, 0.0, -90.0), Yaw(-90.0));
    scene.animation.Add(0.0f, Vec3d());
    // 목표의 방향과 높이는 상관없다.
    MotionWarpStep& step =
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(-100.0, 100.0, 500.0), Yaw(10.0));
    step.target.follows = true;
    scene.PlayInFrames(0.0f, 0.5f, 5);
    CHECK(DegreesBetween(scene.ActorRotation(), Yaw(67.5)) < 0.05);
    scene.PlayInFrames(0.5f, 0.9f, 5);
    // 목표가 바로 곁으로 오면 마지막으로 보던 쪽을 마저 돈다.
    step.target.location = Vec3d(0.4, -0.3, 0.0);
    scene.PlayInFrames(0.9f, 1.0f, 1);
    CHECK(DegreesBetween(scene.ActorRotation(), Yaw(135.0)) < 0.05);

    // 처음부터 곁에 있으면 돌지 않는다.
    Scene beside;
    beside.actor = Transform(Yaw(30.0), Vec3d(), Vec3d::One());
    beside.PlaceMesh(Vec3d(), Yaw(-90.0));
    beside.animation.Add(0.0f, Vec3d());
    beside.AddWindow(0.0f, 1.0f, settings, Vec3d(0.5, 0.0, 0.0));
    beside.PlayInFrames(0.0f, 1.0f, 3);
    CHECK(DegreesBetween(beside.ActorRotation(), Yaw(30.0)) < 1.0e-3);

    // 기울어진 중력에서는 그 높이를 두고 바라본다.
    const Vec3d up(0.0, 0.6, 0.8);
    Scene tilted;
    tilted.up = up;
    tilted.animation.Add(0.0f, Vec3d());
    tilted.AddWindow(0.0f, 1.0f, settings, Vec3d(100.0, 0.0, 0.0) + up * 40.0);
    tilted.PlayInFrames(0.0f, 1.0f, 3);
    CHECK(Distance(tilted.ActorRotation().GetAxisX(), Vec3d(1.0, 0.0, 0.0)) < 1.0e-4);
    CHECK(Distance(tilted.ActorRotation().GetAxisZ(), up) < 1.0e-4);
}

// 메시의 앞(y) 60cm에 있는 기준점을 목표에 놓으면 Actor는 60cm 뒤에 선다.
TEST(MotionWarp_PointsArePutOnTheTarget) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.pointSource = MotionWarpPointSource::Fixed;
    settings.pointTransform = Transform3f(Quat::Identity(), Vec3(0.0f, 160.0f, 0.0f), Vec3::One());
    for (const double size : {1.0, 2.0}) {
        Scene scene;
        scene.PlaceMesh(Vec3d(), Yaw(-90.0), Vec3d::Splat(size));
        // 구간의 끝에서 root는 100cm 앞에 있다.
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(1.0f, Vec3d(0.0, 100.0, 0.0));
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(500.0, 40.0, 0.0));
        scene.PlayInFrames(0.0f, 1.0f, 10);
        CHECK(Distance(scene.ActorLocation(), Vec3d(500.0 - 60.0 * size, 40.0, 0.0)) < 1.0e-2);
        CHECK(DegreesBetween(scene.ActorRotation(), Quatd::Identity()) < 0.02);
    }

    // 본은 구간의 끝에서 읽는다. 본이 돌아 있으면 본의 방향이 목표의 방향에 맞는다.
    settings.pointSource = MotionWarpPointSource::Bone;
    // 본이 기울어 있어 기준점의 높이도 달라진다.
    settings.ignoreHeight = false;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    const auto hand = names.TryIntern("hand");
    const auto foot = names.TryIntern("foot");
    REQUIRE(hand && foot);
    const Quatd handRotation = Rotator<double>(30.0, 90.0, 20.0).ToQuaternion();
    for (const bool found : {true, false}) {
        settings.pointBone = found ? hand.Value() : foot.Value();
        Scene scene;
        scene.PlaceMesh(Vec3d(), Yaw(-90.0));
        scene.animation.hand = hand.Value();
        scene.animation.handFromRoot =
            Transform3d(handRotation, Vec3d(0.0, 60.0, 0.0), Vec3d::One());
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(1.0f, Vec3d(0.0, 100.0, 0.0), Rotator<double>(0.0, 30.0, 0.0));
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(500.0, 0.0, 0.0));
        scene.PlayInFrames(0.0f, 1.0f, 10);
        CHECK(scene.events.missingBones == (found ? 0u : 1u));
        if (!found) {
            CHECK(Distance(scene.ActorLocation(), Vec3d(500.0, 0.0, 0.0)) < 1.0e-2);
            continue;
        }

        const Transform3d mesh = scene.component.ToTransform3d();
        const Vec3d placed = mesh.translation + mesh.rotation.RotateVector(Vec3d(0.0, 60.0, 0.0));
        CHECK(Distance(placed, Vec3d(500.0, 0.0, 0.0)) < 1.0e-2);
        // 손의 방향에서 메시의 상대 회전을 뺀 것이 목표의 방향이다.
        const Quatd handFacing = mesh.rotation * handRotation * Yaw(90.0);
        CHECK(DegreesBetween(handFacing, Quatd::Identity()) < 0.02);
    }
}

TEST(MotionWarp_ArrivesAtTheEndOfTheMotion) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.arriveAtAnimationEnd = true;
    for (const MotionWarpRotationType type :
         {MotionWarpRotationType::Target, MotionWarpRotationType::Facing}) {
        settings.rotationType = type;
        Scene scene;
        scene.PlaceMesh(Vec3d(), Yaw(-90.0), Vec3d::Splat(1.5));
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(0.5f, Vec3d(0.0, 80.0, 0.0), Rotator<double>(0.0, 20.0, 0.0));
        scene.animation.Add(0.8f, Vec3d(30.0, 120.0, 0.0), Rotator<double>(0.0, 75.0, 0.0));
        scene.animation.motionEnd = 0.8f;
        const Vec3d target(300.0, 90.0, 0.0);
        scene.AddWindow(0.0f, 0.5f, settings, target, Yaw(40.0));
        scene.PlayInFrames(0.0f, 0.5f, 12);
        const Quatd atWindowEnd = scene.ActorRotation();
        scene.PlayInFrames(0.5f, 0.8f, 5);
        if (type == MotionWarpRotationType::Target) {
            CHECK(Distance(scene.ActorLocation(), target) < 1.0e-2);
            CHECK(DegreesBetween(scene.ActorRotation(), Yaw(40.0)) < 0.02);
        }

        CHECK(DegreesBetween(scene.ActorRotation(), atWindowEnd * Yaw(55.0)) < 0.02);
    }

    // 구간 뒤에 더 도는 만큼 덜 돌아, 다 마쳤을 때 목표를 바라본다.
    MotionWarpEventSettings facing = RotationOnly(allocator, MotionWarpRotationMethod::Slerp);
    facing.rotationType = MotionWarpRotationType::Facing;
    facing.arriveAtAnimationEnd = true;
    Scene turning;
    turning.PlaceMesh(Vec3d(), Yaw(-90.0));
    turning.animation.Add(0.0f, Vec3d());
    turning.animation.Add(0.5f, Vec3d(), Rotator<double>(0.0, 10.0, 0.0));
    turning.animation.Add(1.0f, Vec3d(), Rotator<double>(0.0, 65.0, 0.0));
    turning.AddWindow(0.0f, 0.5f, facing, Vec3d(100.0, 100.0, 0.0));
    turning.PlayInFrames(0.0f, 0.5f, 4);
    CHECK(DegreesBetween(turning.ActorRotation(), Yaw(-10.0)) < 0.02);
    turning.PlayInFrames(0.5f, 1.0f, 4);
    CHECK(DegreesBetween(turning.ActorRotation(), Yaw(45.0)) < 0.02);

    // 구간이 움직임보다 늦게 끝나면 뺄 것이 없다.
    Scene late;
    late.animation.Add(0.0f, Vec3d());
    late.animation.Add(1.0f, Vec3d(50.0, 0.0, 0.0));
    late.animation.motionEnd = 0.6f;
    late.AddWindow(0.0f, 0.7f, settings, Vec3d(70.0, 0.0, 0.0));
    late.PlayInFrames(0.0f, 0.7f, 4);
    CHECK(Distance(late.ActorLocation(), Vec3d(70.0, 0.0, 0.0)) < 1.0e-2);
}

TEST(MotionWarp_FeetOrActorHeightMeetsTheTarget) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.ignoreHeight = false;
    for (const bool feet : {true, false}) {
        settings.alignFeet = feet;
        Scene scene;
        scene.actor = Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 90.0), Vec3d::One());
        scene.PlaceMesh(Vec3d(0.0, 0.0, -90.0), Yaw(-90.0));
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(1.0f, Vec3d(0.0, 100.0, 50.0));
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(100.0, 0.0, 200.0));
        scene.PlayInFrames(0.0f, 1.0f, 6);
        const double height = feet ? scene.MeshLocation().z : scene.ActorLocation().z;
        CHECK(math::Abs(height - 200.0) < 1.0e-2);
        CHECK(math::Abs(scene.ActorLocation().x - 100.0) < 1.0e-2);
    }

    // 메시가 옆으로도 떨어져 있으면 높이의 차이만 더한다.
    settings.alignFeet = false;
    Scene aside;
    aside.actor = Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 90.0), Vec3d::One());
    aside.PlaceMesh(Vec3d(20.0, 0.0, -90.0), Quatd::Identity());
    aside.animation.Add(0.0f, Vec3d());
    aside.animation.Add(1.0f, Vec3d(100.0, 0.0, 0.0));
    aside.AddWindow(0.0f, 1.0f, settings, Vec3d(150.0, 0.0, 200.0));
    aside.PlayInFrames(0.0f, 1.0f, 6);
    CHECK(Distance(aside.MeshLocation(), Vec3d(150.0, 0.0, 110.0)) < 1.0e-2);
}

} // namespace motion_warp_rotation_tests_file
