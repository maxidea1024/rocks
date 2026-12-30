#include "MotionWarpingScene.h"
#include "WarpWarningLog.h"

#include <Base/InitializerList.h>

// MotionWarpingComponent가 구간을 찾아 목표에 닿게 하는
// 시험이다(Docs/Design/MotionWarping 4.2, 4.3, 4.7절).
namespace rocks::test {
namespace motion_warping_component_tests_file {

using namespace motion_warping_fixture;

constexpr Vec3 Forward(Speed* CompositionLength, 0.0f, 0.0f);
constexpr Vec3d Ledge(120.0, 40.0, 30.0);
constexpr double LedgeYaw = 90.0;

// 프레임 길이와 상관없이 구간의 끝에서 목표에 있고, 그 뒤는 애니메이션 그대로다.
TEST(MotionWarpingComponent_ReachesTarget) {
    struct Case {
        int frames;
        double seconds;
    };

    for (const Case& test : {Case{StepsToEnd, StepSeconds}, Case{3, 0.25}, Case{1, 0.75}}) {
        WarpScene scene;
        REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
        REQUIRE(scene.SetTarget("Ledge", Ledge, LedgeYaw) && !scene.Play(Attack).IsNull());
        scene.Run(test.frames, test.seconds);
        CHECK(IsNear(scene.Location(), Ledge) && Near(scene.Yaw(), LedgeYaw, PlaceTolerance));
        // 앞으로 가던 움직임이 돌아간 방향으로 이어진다.
        scene.Run(1, 0.25);
        CHECK(IsNear(scene.Location(), Ledge + Vec3d(0.0, Speed * 0.25, 0.0)));
    }
}

// 목표가 없거나, 멈춘 목표거나, 구간이 없으면 컴포넌트가 없을 때와 비트까지 같다.
TEST(MotionWarpingComponent_KeepsAnimation) {
    enum class Variant : uint8 {
        NoTarget,
        OtherTarget,
        KeepAnimation,
        NoWindow,
        Disabled
    };

    for (const Mode mode : {Mode::AnimationCompositionsOnly, Mode::Everything}) {
        for (const Variant variant :
             {Variant::NoTarget, Variant::OtherTarget, Variant::KeepAnimation, Variant::NoWindow,
              Variant::Disabled}) {
            WarpScene scene;
            Runner plain;
            REQUIRE(scene.ready && scene.AddRunner(plain));
            REQUIRE(scene.Current().DestroyComponent(plain.warping));
            const Vec3 travel(Speed, 30.0f, 7.0f);
            // 구간의 경계가 프레임의 가운데에 있고 root가 돈다.
            const auto make = [&]() noexcept {
                MutableComposition made = variant == Variant::NoWindow
                                              ? scene.Travel(travel, {})
                                              : scene.Travel(travel, {{"Ledge", 0.3f, 0.7f}});
                return made && scene.Turn(made, 70.0f) ? Move(made) : MutableComposition{};
            };
            for (const Runner& runner : {scene.runner, plain}) {
                scene.Select(runner);
                scene.SetMode(mode);
                REQUIRE(scene.Apply(Attack, make()));
                REQUIRE(!scene.Play(Attack).IsNull());
            }

            CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
                MotionWarpTarget target;
                target.name = scene.N(variant == Variant::OtherTarget ? "Door" : "Ledge");
                target.location = Ledge;
                target.mode = variant == Variant::KeepAnimation
                                  ? MotionWarpTargetMode::KeepAnimation
                                  : MotionWarpTargetMode::Warp;
                CHECK(variant == Variant::NoTarget || c.SetTarget(target).IsOk());
                CHECK(variant != Variant::Disabled || c.SetEnabled(false).IsOk());
            }));
            for (int frame = 0; frame < StepsToEnd + 1; ++frame) {
                scene.Run(1);
                CHECK(scene.Location(scene.runner.mesh) == scene.Location(plain.mesh));
            }

            const bool passes = variant != Variant::NoWindow && variant != Variant::Disabled;
            CHECK(scene.notices.Count('B') == (passes ? 1u : 0u) &&
                  scene.notices.Count('E') == (passes ? 1u : 0u));
        }
    }
}

// Hold는 구간이 맞추는 성분을 멈춘다. Warp로 돌리면 남은 구간에서 목표에 닿는다.
TEST(MotionWarpingComponent_HoldTarget) {
    WarpScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    const auto setMode = [&](MotionWarpTargetMode mode) noexcept {
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            MotionWarpTarget target;
            target.name = scene.N("Ledge");
            target.location = Ledge;
            target.mode = mode;
            CHECK(c.SetTarget(target).IsOk());
        }));
    };
    setMode(MotionWarpTargetMode::Hold);
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(4);
    CHECK(IsNear(scene.Location(), Vec3d(Speed * WindowStart, 0.0, 0.0)));
    Array<MotionWarpWindowInfo> windows(scene.fixture.allocator);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.CopyActiveWindows(windows).IsOk() && c.IsInWindow(scene.N("Ledge")));
    }));
    REQUIRE(windows.Size() == 1);
    CHECK(windows[0].phase == MotionWarpWindowPhase::Paused);
    setMode(MotionWarpTargetMode::Warp);
    scene.Run(2);
    CHECK(IsNear(scene.Location(), Ledge));
}

// 알림의 차례와 값이다. beforeUpdate는 구간을 지나는 진행에만 나온다.
TEST(MotionWarpingComponent_Notices) {
    WarpScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    const auto handle = scene.Play(Attack);
    REQUIRE(!handle.IsNull() && scene.SetTarget("Ledge", Ledge));
    scene.Run(2);
    CHECK(scene.notices.Is(""));
    scene.Run(1);
    CHECK(scene.notices.Is("UB"));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.IsInWindow(scene.N("Ledge")) && !c.IsInWindow(scene.N("Door")) &&
              !c.IsInWindow(Name{}));
        // 뒤에 덧붙인다.
        Array<MotionWarpWindowInfo> windows(scene.fixture.allocator);
        REQUIRE(windows.TryPushBack(MotionWarpWindowInfo()) && c.CopyActiveWindows(windows));
        REQUIRE(windows.Size() == 2);
        CHECK(windows[1].handle == handle && windows[1].target == scene.N("Ledge") &&
              windows[1].start == WindowStart && windows[1].end == WindowEnd &&
              windows[1].phase == MotionWarpWindowPhase::Active && !windows[1].isStarting);
    }));
    scene.Run(4);
    REQUIRE(scene.notices.Is("UBUUUE"));
    const SeenWarpNotice& began = scene.notices.seen[1];
    const SeenWarpNotice& ended = scene.notices.seen[5];
    CHECK(began.window.handle == handle && began.window.target == scene.N("Ledge") &&
          began.window.phase == MotionWarpWindowPhase::Active);
    CHECK(ended.window.handle == handle && ended.window.start == WindowStart &&
          ended.window.end == WindowEnd && ended.reason == MotionWarpWindowEnd::Reached &&
          ended.window.phase == MotionWarpWindowPhase::Waiting);
    CHECK(scene.Warping(
        [&](MotionWarpingComponent& c) noexcept { CHECK(!c.IsInWindow(scene.N("Ledge"))); }));

    // 한 진행에 두 구간을 지나면 지난 차례대로 나온다.
    WarpScene quick;
    REQUIRE(quick.ready &&
            quick.Apply(Attack, quick.Travel(Forward, {{"First", 0.125f, 0.25f},
                                                       {"", 0.25f, 0.375f},
                                                       {"Last", 0.5f, 0.75f}})) &&
            !quick.Play(Attack).IsNull());
    quick.Run(1, 0.625);
    REQUIRE(quick.notices.Is("UBEBEB"));
    CHECK(quick.notices.seen[1].window.target == quick.N("First") &&
          quick.notices.seen[3].window.target.IsNone() &&
          quick.notices.seen[5].window.target == quick.N("Last"));
}

// 이동 배율 구간은 목표가 없어도 쓴다.
TEST(MotionWarpingComponent_ScaleWindow) {
    for (const Mode mode : {Mode::AnimationCompositionsOnly, Mode::Everything}) {
        WarpScene scene;
        scene.SetMode(mode);
        REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{""}})) &&
                !scene.Play(Attack).IsNull());
        scene.Run(StepsToEnd);
        // 모두 섞는 방식은 블렌드 인 중인 첫 프레임의 움직임이 반이다.
        const double faded = mode == Mode::Everything ? StepSeconds * 0.5 : 0.0;
        CHECK(IsNear(scene.Location(),
                     Vec3d(Speed * (WindowEnd + (WindowEnd - WindowStart) - faded), 0.0, 0.0)));
    }
}

// 재생 둘의 움직임을 이어 붙이는 방식이면 뒤 재생의 구간은 앞 재생이 옮긴 만큼을 넣고 맞춘다.
TEST(MotionWarpingComponent_TwoPlaybacks) {
    WarpScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Vec3(0.0f, Speed, 0.0f), {})) &&
            scene.Apply(Wave, scene.Travel(Forward, {{"Ledge"}}, "Face", "Mouth")) &&
            scene.SetTarget("Ledge", Ledge));
    REQUIRE(!scene.Play(Attack).IsNull() && !scene.Play(Wave).IsNull());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Ledge));
}

// 모두 섞는 방식이면 목표가 있는 구간을 지나는 재생이 전체를 대신한다. 레이어가 root를 덮지 않아
// 몫이 없는 재생도 그렇다. 그런 재생이 여럿이면 가장 늦게 시작한 것을 쓴다.
TEST(MotionWarpingComponent_EverythingReplacesMotion) {
    WarpScene scene;
    scene.SetMode(Mode::Everything);
    const Vec3d door(-60.0, 80.0, 0.0);
    // 메시가 내놓을 움직임이 있어야 몫이 없는 재생도 목록에 든다.
    REQUIRE(scene.ready && scene.PlayMovingClip() &&
            scene.Apply(Attack, scene.Travel(Forward, {{"Door"}})) &&
            scene.Apply(Wave, scene.Travel(Forward, {{"Ledge"}}, "Face", "Mouth")) &&
            scene.SetTarget("Ledge", Ledge) && scene.SetTarget("Door", door));
    const auto first = scene.Play(Attack);
    const auto second = scene.Play(Wave);
    REQUIRE(!first.IsNull() && !second.IsNull());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Ledge));
    // 쓰지 않은 재생의 구간은 시작하지 않는다.
    CHECK(scene.notices.Count('B') == 1 && scene.notices.EndsWith(MotionWarpWindowEnd::Reached) &&
          scene.notices.seen.Last().window.handle == second);
}

// 클립의 구간은 켰을 때만 찾는다.
TEST(MotionWarpingComponent_ClipWindows) {
    for (const bool usesClipWindows : {false, true}) {
        WarpScene scene;
        MutableComposition made = scene.Travel(Forward, {});
        REQUIRE(scene.ready && made);
        AnimationClipData& clip = EditClip(made->clips[0]);
        clip.hasEventSettings = true;
        REQUIRE(scene.AddWindows(clip.events, {{"Ledge"}}) && scene.Apply(Attack, made));
        REQUIRE(scene.Warping(
            [&](MotionWarpingComponent& c) noexcept { c.usesClipWindows = usesClipWindows; }));
        REQUIRE(scene.SetTarget("Ledge", Ledge) && !scene.Play(Attack).IsNull());
        scene.Run(StepsToEnd);
        CHECK(IsNear(scene.Location(), usesClipWindows ? Ledge : Vec3d(Speed * 0.75, 0.0, 0.0)));
    }
}

// 기준점이 본이면 본이 목표에 온다. 없는 본이면 root를 놓고 한 번 경고한다.
TEST(MotionWarpingComponent_PointBone) {
    for (const bool hasBone : {true, false}) {
        WarpWarningLog log;
        WarpScene scene;
        MutableComposition made = scene.Travel(Forward, {{"Ledge"}});
        REQUIRE(log.ready && scene.ready && made);
        MotionWarpEventSettings& settings =
            *made->events[0].settings.Get<MotionWarpEventSettings>();
        settings.pointSource = MotionWarpPointSource::Bone;
        settings.pointBone = scene.N(hasBone ? "arm" : "tail");
        REQUIRE(scene.Apply(Attack, made) && scene.SetTarget("Ledge", Ledge) &&
                !scene.Play(Attack).IsNull());
        scene.Run(StepsToEnd);
        const Vec3d arm(hasBone ? PlayedArm : 0.0f, 0.0, 0.0);
        CHECK(IsNear(scene.Location() + arm, Ledge));
        CHECK(log.Count("does not have the warp point bone") == (hasBone ? 0u : 1u));
    }
}

// 맞지 않는 구간은 재생마다 한 번 경고한다.
TEST(MotionWarpingComponent_WindowProblems) {
    WarpWarningLog log;
    WarpScene scene;
    // 1.75초에 블렌드 아웃을 시작하면 움직임이 끝난다.
    REQUIRE(log.ready && scene.ready &&
            scene.Apply(Attack, scene.Travel(Forward, {{"Ledge", 1.25f, 1.9f}})) &&
            !scene.Play(Attack).IsNull());
    scene.Run(4);
    CHECK(log.Count("ends after the root motion stops") == 1);
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(4);
    CHECK(log.Count("ends after the root motion stops") == 2);
}

// Actor에 둘을 붙이면 앞의 것만 일하고, 뒤의 것은 등록할 때 경고한다.
TEST(MotionWarpingComponent_SecondIsNotUsed) {
    WarpWarningLog log;
    WarpScene scene;
    REQUIRE(log.ready && scene.ready);
    CHECK(log.Count("is not used because another one comes first") == 0);
    const ObjectHandle second = scene.AddWarping(scene.runner.actor);
    REQUIRE(!second.IsNull());
    CHECK(log.Count("is not used because another one comes first") == 1);
    REQUIRE(scene.Warping(second, [&](MotionWarpingComponent& c) noexcept {
        CHECK(c.SetTargetTransform(scene.N("Ledge"), Ledge, Rotator<double>()).IsOk());
    }));
    REQUIRE(scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})) &&
            !scene.Play(Attack).IsNull());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Vec3d(Speed * WindowEnd, 0.0, 0.0)));
}

} // namespace motion_warping_component_tests_file
} // namespace rocks::test
