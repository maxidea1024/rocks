// 오차를 고치는 빠르기의 시험이다(Docs/Design/MotionWarping 3.8절).
#include "MotionWarpTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>

using namespace rocks;

namespace motion_warp_pace_tests_file {

using namespace rocks::motion_warp_test;
using Source = MotionWarpPaceSource;

constexpr double Near = 1.0e-2;
constexpr uint32 Frames = 16;

double Between(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

Vec3d RandomVector(RandomStream& random, double size) noexcept {
    return Vec3d(Between(random, -size, size), Between(random, -size, size),
                 Between(random, -size, size));
}

// 1초에 200cm를 고르게 걷는다.
void AddWalk(TestAnimation& animation) noexcept {
    animation.Add(0.0f, Vec3d());
    animation.Add(1.0f, Vec3d(200.0, 0.0, 0.0));
}

MotionWarpEventSettings TranslationOnly(Allocator& allocator, Source source) noexcept {
    MotionWarpEventSettings settings(allocator);
    settings.warpRotation = false;
    settings.translationPace.source = source;
    settings.translationPace.easing = BlendEasing::Linear;
    return settings;
}

double YawOf(const Scene& scene) noexcept {
    const Vec3d forward = scene.ActorRotation().RotateVector(Vec3d(1.0, 0.0, 0.0));
    return math::RadiansToDegrees(math::Atan2(forward.y, forward.x));
}

// 고치기 시작하는 자리까지는 그대로 가고, 마치는 자리에서 다 고친다. 두 자리가 같으면 한 번에
// 옮긴다.
TEST(MotionWarpPace_Ratios) {
    SystemAllocator allocator;
    struct Case {
        float start;
        float end;
    };
    for (const Case& entry : {Case{0.25f, 0.5f}, Case{0.5f, 0.5f}, Case{0.0f, 0.0f},
                              Case{1.0f, 1.0f}, Case{0.0f, 0.3f}}) {
        MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Easing);
        settings.translationPace.startRatio = entry.start;
        settings.translationPace.endRatio = entry.end;
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(200.0, 100.0, 0.0));
        for (uint32 frame = 1; frame <= Frames; ++frame) {
            const float time = static_cast<float>(frame) / Frames;
            (void)scene.Play(static_cast<float>(frame - 1) / Frames, time);
            const double length = double{entry.end} - double{entry.start};
            const double share =
                time >= entry.end ? 1.0
                : time <= entry.start
                    ? 0.0
                    : math::Clamp((double{time} - double{entry.start}) / length, 0.0, 1.0);
            CHECK(Distance(scene.MeshLocation(), Vec3d(200.0 * double{time}, 100.0 * share, 0.0)) <
                  Near);
        }
    }

    // 늦게 준 목표는 남은 구간에서 잰다.
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Easing);
    settings.translationPace.endRatio = 0.5f;
    Scene late;
    AddWalk(late.animation);
    MotionWarpStep& step = late.AddWindow(0.0f, 1.0f, settings, Vec3d(200.0, 100.0, 0.0));
    step.target.exists = false;
    (void)late.Play(0.0f, 0.5f);
    step.target.exists = true;
    (void)late.Play(0.5f, 0.625f);
    CHECK(Distance(late.MeshLocation(), Vec3d(125.0, 50.0, 0.0)) < Near);
    (void)late.Play(0.625f, 0.75f);
    CHECK(Distance(late.MeshLocation(), Vec3d(150.0, 100.0, 0.0)) < Near);
}

// 지나간 길이나 돈 각에 비례한다. 움직이지 않으면 시간에 나눈다.
TEST(MotionWarpPace_FollowsLengthAndTurn) {
    SystemAllocator allocator;
    for (const Source source : {Source::PathLength, Source::TurnedAngle}) {
        for (const bool moves : {true, false}) {
            const MotionWarpEventSettings settings = TranslationOnly(allocator, source);
            Scene scene;
            const double length = moves ? 200.0 : 0.0;
            const double turn = moves ? 90.0 : 0.0;
            scene.animation.Add(0.0f, Vec3d());
            scene.animation.Add(0.25f, Vec3d(length * 0.75, 0.0, 0.0),
                                Rotator<double>(0.0, turn * 0.2, 0.0));
            scene.animation.Add(1.0f, Vec3d(length, 0.0, 0.0), Rotator<double>(0.0, turn, 0.0));
            scene.AddWindow(0.0f, 1.0f, settings, Vec3d(length, 100.0, 0.0));
            const double first = !moves ? 0.25 : source == Source::PathLength ? 0.75 : 0.2;
            for (uint32 frame = 1; frame <= Frames; ++frame) {
                const float time = static_cast<float>(frame) / Frames;
                (void)scene.Play(static_cast<float>(frame - 1) / Frames, time);
                const double share = time <= 0.25f
                                         ? first * double{time} / 0.25
                                         : first + (1.0 - first) * (double{time} - 0.25) / 0.75;
                CHECK(math::Abs(scene.MeshLocation().y - 100.0 * share) < Near);
            }
        }
    }
}

// 회전도 애니메이션이 도는 만큼 고친다. 갔다가 돌아오는 회전은 곡선을 따른다.
TEST(MotionWarpPace_AutomaticTurn) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.warpTranslation = false;
    settings.rotationPace.source = Source::Automatic;
    for (const bool returns : {false, true}) {
        Scene scene;
        const double turn = returns ? 1.0 : 90.0;
        scene.animation.Add(0.0f, Vec3d());
        scene.animation.Add(0.25f, Vec3d(), Rotator<double>(0.0, 60.0, 0.0));
        scene.animation.Add(1.0f, Vec3d(), Rotator<double>(0.0, turn, 0.0));
        const MotionWarpStep& step =
            scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(turn + 30.0));
        (void)scene.Play(0.0f, 0.25f);
        CHECK(step.state.followsTurn != returns);
        const double share = returns ? 0.25 : 60.0 / 90.0;
        CHECK(math::Abs(YawOf(scene) - (60.0 + 30.0 * share)) < 0.05);
        scene.PlayInFrames(0.25f, 1.0f, 7);
        CHECK(math::Abs(YawOf(scene) - (turn + 30.0)) < 0.05);
    }
}

// 가는 방향과 옆 방향을 따로 고친다. 높이는 옆 방향의 빠르기를 따른다.
TEST(MotionWarpPace_Sideways) {
    SystemAllocator allocator;
    const Vec3d target(300.0, 100.0, 50.0);
    // 돌아 있는 메시라도 가는 방향은 World에서 잰다.
    for (const double facing : {0.0, 90.0}) {
        MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Automatic);
        settings.ignoreHeight = false;
        settings.separatesSideways = true;
        settings.sidewaysPace.source = Source::Easing;
        settings.sidewaysPace.easing = BlendEasing::Linear;
        settings.sidewaysPace.endRatio = 0.5f;
        const auto play = [&](float end) noexcept {
            Scene scene;
            AddWalk(scene.animation);
            scene.actor = Transform(Yaw(facing), Vec3d(), Vec3d::One());
            scene.component = scene.actor;
            scene.AddWindow(0.0f, 1.0f, settings, Yaw(facing).RotateVector(target));
            scene.PlayInFrames(0.0f, end, 8);
            return Yaw(facing).UnrotateVector(scene.MeshLocation());
        };
        CHECK(Distance(play(0.5f), Vec3d(150.0, 100.0, 50.0)) < Near);
        CHECK(Distance(play(1.0f), target) < Near);
        settings.sidewaysPace.source = Source::None;
        CHECK(Distance(play(1.0f), Vec3d(300.0, 0.0, 0.0)) < Near);
        settings.sidewaysPace.source = Source::Easing;
        settings.translationPace.source = Source::None;
        CHECK(Distance(play(1.0f), Vec3d(200.0, 100.0, 50.0)) < Near);
    }

    // 제자리 애니메이션이면 Actor의 앞이 가는 방향이다.
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Easing);
    settings.separatesSideways = true;
    settings.sidewaysPace.source = Source::None;
    Scene standing;
    standing.animation.Add(0.0f, Vec3d());
    standing.PlaceMesh(Vec3d(), Yaw(-90.0));
    standing.AddWindow(0.0f, 1.0f, settings, target);
    (void)standing.Play(0.0f, 1.0f);
    CHECK(Distance(standing.MeshLocation(), Vec3d(300.0, 0.0, 0.0)) < Near);
}

// 애니메이션을 따라 고치는 방향이 하나라도 있으면 더한 이동을 자른다.
TEST(MotionWarpPace_SpeedLimit) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Easing);
    settings.maxSpeedRatio = 1.5f;
    settings.separatesSideways = true;
    settings.sidewaysPace.source = Source::Easing;
    for (const Source sideways : {Source::Easing, Source::PathLength}) {
        settings.sidewaysPace.source = sideways;
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 1.0f, settings, Vec3d(200.0, 1000.0, 0.0));
        scene.PlayInFrames(0.0f, 1.0f, 10);
        const bool isLimited = scene.MeshLocation().Length() < 300.1;
        CHECK(isLimited == (sideways == Source::PathLength));
    }
}

// 이동을 구간의 끝보다 먼저 마치는 빠르기에서 막혔다가 풀리면 남은 구간에 나눠 돌아간다. 마치기
// 바로 전에 풀려도, 마친 뒤에 풀려도 한 번에 옮기지 않는다.
TEST(MotionWarpPace_Blocked) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Automatic);
    settings.translationPace.endRatio = 0.5f;
    const Vec3d target(200.0, 100.0, 0.0);
    constexpr uint32 FrameCount = 20;
    constexpr uint32 BlockedFrames = 4;
    // 이 프레임까지 막혔다.
    for (const uint32 released : {0u, 9u, 14u}) {
        Scene scene;
        AddWalk(scene.animation);
        const MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, target);
        double farthest = 0.0;
        for (uint32 frame = 1; frame <= FrameCount; ++frame) {
            const Transform actor = scene.actor;
            const Transform component = scene.component;
            const Vec3d before = scene.MeshLocation();
            (void)scene.Play(static_cast<float>(frame - 1) / FrameCount,
                             static_cast<float>(frame) / FrameCount);
            if (frame <= released && frame + BlockedFrames > released) {
                scene.actor = actor;
                scene.component = component;
            }

            farthest = math::Max(farthest, Distance(scene.MeshLocation(), before));
            if (frame == FrameCount - 1) {
                CHECK(step.state.phase == MotionWarpWindowPhase::Active);
            }
        }

        CHECK(step.state.startedAt == 0.0f && farthest < 30.0);
        CHECK(Distance(scene.MeshLocation(), target) < Near);
        CHECK(scene.events.Began(0) && scene.events.Ended(0, MotionWarpWindowEnd::Reached) &&
              scene.events.IsDone());
    }
}

// 밀어내는 바닥 위에서도 옆 방향은 제 빠르기대로 마치고, 프레임 속도가 달라도 같은 길을 간다.
TEST(MotionWarpPace_CarriedEveryFrame) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Automatic);
    settings.separatesSideways = true;
    settings.sidewaysPace.source = Source::Easing;
    settings.sidewaysPace.startRatio = 0.25f;
    settings.sidewaysPace.endRatio = 0.5f;
    const Vec3d target(200.0, 100.0, 0.0);
    // 가는 방향으로 미는 바닥과 옆으로 미는 바닥이다(cm/s).
    for (const Vec3d& carried :
         {Vec3d(-100.0, 0.0, 0.0), Vec3d(-45.0, 0.0, 0.0), Vec3d(0.0, -300.0, 0.0)}) {
        Vec3d halfway[4];
        Vec3d late[4];
        const uint32 rates[4] = {30, 60, 120, 240};
        for (uint32 rate = 0; rate < 4; ++rate) {
            const uint32 count = rates[rate];
            const float seconds = 1.0f / static_cast<float>(count);
            Scene scene;
            AddWalk(scene.animation);
            const MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, target);
            double farthest = 0.0;
            for (uint32 frame = 1; frame <= count; ++frame) {
                const Vec3d before = scene.MeshLocation();
                (void)scene.Play(static_cast<float>(frame - 1) * seconds,
                                 frame == count ? 1.0f : static_cast<float>(frame) * seconds);
                farthest = math::Max(farthest, Distance(scene.MeshLocation(), before));
                CHECK(step.state.startedAt == 0.0f);
                if (frame == count) {
                    CHECK(Distance(scene.MeshLocation(), target) < Near);
                    break;
                }

                const Vec3d pushed = scene.ActorLocation() + carried * double{seconds};
                scene.actor = Transform(Quatd::Identity(), pushed, Vec3d::One());
                scene.component = scene.actor;
                halfway[rate] = frame * 2 == count ? scene.MeshLocation() : halfway[rate];
                late[rate] = frame * 10 == count * 9 ? scene.MeshLocation() : late[rate];
            }

            // 한 번에 튀지 않는다. 가장 빠를 때도 2,200cm/s 아래다.
            CHECK(farthest < 2200.0 * double{seconds});
        }

        for (uint32 rate = 1; rate < 4; ++rate) {
            CHECK(Distance(halfway[rate], halfway[0]) < 8.0);
            CHECK(Distance(late[rate], late[0]) < 12.0);
        }

        if (carried.y == 0.0) {
            CHECK(math::Abs(halfway[3].y - 100.0) < Near);
        }
    }
}

// 먼저 마친 빠르기에서 생긴 오차는 밀려난 것이 아니어도 한 번에 옮기지 않는다: 겹친 구간이 옮겨
// 두었거나, 재생이 건너뛰었거나, 한동안 계산하지 않았다.
TEST(MotionWarpPace_SpreadsLateErrors) {
    SystemAllocator allocator;
    constexpr uint32 Rate = 60;
    constexpr double Largest = 12.0;
    const auto timeOf = [](uint32 frame) noexcept { return static_cast<float>(frame) / Rate; };
    const auto playFrom = [&](Scene& scene, uint32 begin, uint32 end) noexcept {
        double farthest = 0.0;
        for (uint32 frame = begin; frame < end; ++frame) {
            const Vec3d before = scene.MeshLocation();
            (void)scene.Play(timeOf(frame), timeOf(frame + 1));
            farthest = math::Max(farthest, Distance(scene.MeshLocation(), before));
        }

        return farthest;
    };
    const Vec3d target(200.0, 0.0, 0.0);
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Easing);
    settings.translationPace.endRatio = 0.3f;
    MotionWarpEventSettings other = TranslationOnly(allocator, Source::Automatic);
    Scene overlapped;
    AddWalk(overlapped.animation);
    overlapped.AddWindow(0.0f, 1.0f, settings, target);
    overlapped.AddWindow(0.4f, 0.6f, other, Vec3d(120.0, 100.0, 0.0));
    CHECK(playFrom(overlapped, 0, 36) < Largest);
    CHECK(Distance(overlapped.MeshLocation(), Vec3d(120.0, 100.0, 0.0)) < Near);
    CHECK(playFrom(overlapped, 36, 60) < Largest);
    CHECK(Distance(overlapped.MeshLocation(), target) < Near);

    // 재생이 구간 안의 다른 자리로 옮겨 간다.
    settings.translationPace.endRatio = 0.5f;
    struct Jump {
        uint32 from;
        uint32 to;
    };
    for (const Jump& jump : {Jump{36, 48}, Jump{54, 36}, Jump{24, 29}}) {
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 1.0f, settings, target);
        CHECK(playFrom(scene, 0, jump.from) < Largest);
        CHECK(playFrom(scene, jump.to, Rate) < Largest);
        CHECK(Distance(scene.MeshLocation(), target) < Near);
    }

    // 제자리 애니메이션에서 한동안 움직임을 쓰지 않았다.
    Scene settled;
    settled.animation.Add(0.0f, Vec3d());
    settled.AddWindow(0.0f, 1.0f, settings, target);
    CHECK(playFrom(settled, 0, 12) < Largest);
    AnimationCompositionRange skipped;
    skipped.begin = timeOf(12);
    skipped.end = timeOf(36);
    SettleMotionWarpWindows(settled.Steps(), Span<const AnimationCompositionRange>(&skipped, 1),
                            settled.events);
    CHECK(playFrom(settled, 36, Rate) < Largest);
    CHECK(Distance(settled.MeshLocation(), target) < Near);
}

// 먼저 마친 빠르기 위에 배율 구간이 겹쳐도 멀리 날아가지 않는다.
TEST(MotionWarpPace_ScaledAfterTheEnd) {
    SystemAllocator allocator;
    const Vec3d target(200.0, 100.0, 0.0);
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Easing);
    settings.translationPace.endRatio = 0.5f;
    for (const float amount : {0.5f, 2.0f, 3.0f}) {
        RootMotionScaleEventSettings scale;
        scale.scale = Vec3::Splat(amount);
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.0f, 1.0f, settings, target);
        scene.AddScale(0.6f, 1.0f, scale);
        for (uint32 frame = 0; frame < 60; ++frame) {
            (void)scene.Play(static_cast<float>(frame) / 60.0f,
                             static_cast<float>(frame + 1) / 60.0f);
            CHECK(scene.MeshLocation().Length() < 320.0);
        }

        CHECK(Distance(scene.MeshLocation(), target) < 20.0);
    }
}

// 따라가는 목표는 마친 뒤에도 늦지 않게 따라가고, 막혔다가 풀리면 벗어난 만큼만 나눠 고친다.
TEST(MotionWarpPace_FollowsTargetAfterTheEnd) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Easing);
    settings.translationPace.endRatio = 0.5f;
    for (const bool isBlocked : {false, true}) {
        Scene scene;
        AddWalk(scene.animation);
        MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Vec3d());
        step.target.follows = true;
        const auto targetAt = [](uint32 frame) noexcept {
            return Vec3d(200.0, 60.0 * frame / Frames, 0.0);
        };
        for (uint32 frame = 0; frame < Frames; ++frame) {
            const Transform actor = scene.actor;
            const Vec3d before = scene.MeshLocation();
            step.target.location = targetAt(frame);
            (void)scene.Play(static_cast<float>(frame) / Frames,
                             static_cast<float>(frame + 1) / Frames);
            CHECK(Distance(scene.MeshLocation(), before) < 30.0);
            if (isBlocked && frame >= 9 && frame < 12) {
                scene.actor = actor;
                scene.component = actor;
            } else if (!isBlocked && frame >= Frames / 2) {
                const double time = static_cast<double>(frame + 1) / Frames;
                CHECK(Distance(scene.MeshLocation(), Vec3d(200.0 * time, targetAt(frame).y, 0.0)) <
                      Near);
            }
        }

        CHECK(Distance(scene.MeshLocation(), targetAt(Frames - 1)) < Near);
    }
}

// 구간의 끝에서 마치면 막혀도 따로 나누지 않는다. 남은 구간에 이미 나눠 고친다.
TEST(MotionWarpPace_WholeWindowKeepsNoDisplacement) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = TranslationOnly(allocator, Source::Automatic);
    Scene scene;
    AddWalk(scene.animation);
    const MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Vec3d(200.0, 100.0, 0.0));
    (void)scene.Play(0.0f, 0.5f);
    scene.actor = Transform(Quatd::Identity(), Vec3d(), Vec3d::One());
    scene.component = scene.actor;
    (void)scene.Play(0.5f, 0.75f);
    CHECK(step.state.startedAt == 0.0f && step.state.displaced == Vec3d());
}

// 어떤 빠르기에서도 구간의 끝에서 자리와 방향이 맞는다.
TEST(MotionWarpPace_ArrivesWhateverThePace) {
    SystemAllocator allocator;
    RandomStream random(29);
    const auto randomize = [&](MotionWarpPace& pace) noexcept {
        pace.source = static_cast<Source>(random.NextUInt32Below(4));
        pace.easing = static_cast<BlendEasing>(
            random.NextUInt32Below(static_cast<uint32>(BlendEasing::Custom)));
        pace.endRatio = static_cast<float>(Between(random, 0.0, 1.0));
        pace.startRatio = random.NextBool()
                              ? 0.0f
                              : pace.endRatio * static_cast<float>(Between(random, 0.0, 1.0));
    };
    for (uint32 round = 0; round < 1500; ++round) {
        Scene scene;
        const double size = Between(random, 0.5, 2.0);
        scene.PlaceMesh(Vec3d(0.0, 0.0, -88.0), Yaw(-90.0), Vec3d::Splat(size));
        for (uint32 key = 0; key <= 8; ++key) {
            scene.animation.Add(static_cast<float>(key) / 8.0f,
                                Vec3d(0.0, 30.0 * key, 0.0) + RandomVector(random, 40.0),
                                Rotator<double>(0.0, Between(random, -90.0, 90.0), 0.0));
        }

        MotionWarpEventSettings settings(allocator);
        settings.ignoreHeight = false;
        randomize(settings.translationPace);
        randomize(settings.sidewaysPace);
        randomize(settings.rotationPace);
        settings.separatesSideways = random.NextBool();
        settings.turnsTowardMovement = random.NextBool();
        settings.turnSmoothingMs = static_cast<float>(Between(random, 0.0, 200.0));
        settings.ignoresTilt = random.NextBool();
        settings.pointSource = MotionWarpPointSource::Fixed;
        settings.pointTransform.translation = Vec3(RandomVector(random, 100.0));
        const Vec3d target = RandomVector(random, 300.0);
        const Quatd facing = Yaw(Between(random, -180.0, 180.0));
        const MotionWarpStep& step = scene.AddWindow(0.1f, 0.9f, settings, target, facing);
        scene.PlayInFrames(0.0f, 0.9f, random.NextUInt32Below(30) + 1);
        REQUIRE(step.goal.HasValue());
        CHECK(Distance(step.goal->location, scene.MeshLocation()) < Near);
        // 기준점은 목표에 놓이고 목표의 방향을 본다. root에서 본 자리로 구한다.
        const Transform3f root = scene.animation.RootTransform(0.9f);
        const Vec3d point = Quatd(root.rotation)
                                .UnrotateVector(Vec3d(settings.pointTransform.translation) -
                                                Vec3d(root.translation));
        const Transform3d mesh = scene.component.ToTransform3d();
        const Vec3d placed = mesh.translation + mesh.rotation.RotateVector(mesh.scale * point);
        CHECK(Distance(placed, target) < 0.05);
        CHECK(DegreesBetween(mesh.rotation * Quatd(root.rotation).Conjugate() * Yaw(90.0), facing) <
              0.05);
    }
}

// 돌기 시작하기 전의 시간은 속도의 상한에 넣지 않는다. 그래서 처음부터 끝의 방향을 안다.
TEST(MotionWarpPace_ClampedTurnFromTheStartRatio) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.warpTranslation = false;
    settings.rotationMethod = MotionWarpRotationMethod::ClampedSlerp;
    settings.maxRotationRate = 90.0f;
    settings.rotationPace.startRatio = 0.5f;
    Scene scene;
    AddWalk(scene.animation);
    const MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Vec3d(), Yaw(90.0));
    for (uint32 frame = 1; frame <= Frames; ++frame) {
        (void)scene.Play(static_cast<float>(frame - 1) / Frames,
                         static_cast<float>(frame) / Frames);
        REQUIRE(step.goal.HasValue());
        CHECK(DegreesBetween(step.goal->rotation, Yaw(45.0)) < 0.05);
        CHECK(frame > Frames / 2 || math::Abs(YawOf(scene)) < 0.05);
    }

    CHECK(math::Abs(YawOf(scene) - 45.0) < 0.05);
}

// 목표나 기준점이 기울어도 Actor는 서 있다. 앞이 바로 위인 목표에서도 방향을 구한다.
TEST(MotionWarpPace_IgnoresTilt) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.warpTranslation = false;
    settings.pointSource = MotionWarpPointSource::Fixed;
    for (const bool ignoresTilt : {true, false}) {
        for (const double pointRoll : {0.0, 35.0}) {
            settings.ignoresTilt = ignoresTilt;
            settings.pointTransform.rotation =
                Quat(Rotator<double>(0.0, 0.0, pointRoll).ToQuaternion());
            Scene scene;
            AddWalk(scene.animation);
            scene.AddWindow(0.0f, 1.0f, settings, Vec3d(),
                            Rotator<double>(30.0, 50.0, 0.0).ToQuaternion());
            scene.PlayInFrames(0.0f, 1.0f, 5);
            const double up = scene.ActorRotation().RotateVector(Vec3d(0.0, 0.0, 1.0)).z;
            CHECK((up > 0.99999) == ignoresTilt);
            CHECK(!ignoresTilt || pointRoll != 0.0 || math::Abs(YawOf(scene) - 50.0) < 0.05);
        }
    }

    // 바라보는 방향도 세운 몸에서 구한다. 기준점이 머리 위에 있으므로 목표를 똑바로 본다.
    MotionWarpEventSettings looking(allocator);
    looking.ignoresTilt = true;
    looking.rotationType = MotionWarpRotationType::Facing;
    looking.rotationOffset = Rotator<double>(0.0, 0.0, 40.0);
    looking.pointSource = MotionWarpPointSource::Fixed;
    looking.pointTransform.translation = Vec3(200.0f, 0.0f, 100.0f);
    Scene facing;
    AddWalk(facing.animation);
    facing.AddWindow(0.0f, 1.0f, looking, Vec3d(400.0, 0.0, 0.0));
    facing.PlayInFrames(0.0f, 1.0f, 5);
    CHECK(math::Abs(YawOf(facing)) < 0.05);

    settings.ignoresTilt = true;
    settings.pointSource = MotionWarpPointSource::None;
    Scene vertical;
    AddWalk(vertical.animation);
    // 앞이 위이고 오른쪽이 World의 y다. 누웠던 몸을 일으키면 앞은 x다.
    vertical.AddWindow(0.0f, 1.0f, settings, Vec3d(),
                       Rotator<double>(90.0, 0.0, 0.0).ToQuaternion());
    (void)vertical.Play(0.0f, 1.0f);
    CHECK(math::Abs(YawOf(vertical)) < 0.05 &&
          vertical.ActorRotation().RotateVector(Vec3d(0.0, 0.0, 1.0)).z > 0.99999);
}

} // namespace motion_warp_pace_tests_file
