// 구간의 상태와 알림, 겹친 구간의 시험이다(Docs/Design/MotionWarping 3.1절, 3.5절).
#include "MotionWarpTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

using namespace rocks;

namespace motion_warp_window_tests_file {

using namespace rocks::motion_warp_test;

AnimationCompositionRange Range(float begin, float end) noexcept {
    AnimationCompositionRange range;
    range.begin = begin;
    range.end = end;
    return range;
}

// 1초에 앞으로 100cm 가는 동작이다.
void AddWalk(TestAnimation& animation) noexcept {
    animation.Add(0.0f, Vec3d());
    animation.Add(1.0f, Vec3d(100.0, 0.0, 0.0));
}

MotionWarpEventSettings MoveSettings(Allocator& allocator) noexcept {
    MotionWarpEventSettings settings(allocator);
    settings.warpRotation = false;
    return settings;
}

double X(const Scene& scene) noexcept {
    return scene.ActorLocation().x;
}

// 구간 밖의 움직임은 그대로이고, 한 번에 지나가도 나눠 지나가도 같은 자리에 닿는다.
TEST(MotionWarp_WindowIsCutOutOfTheStep) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = MoveSettings(allocator);
    for (const uint32 frames : {1u, 2u, 3u, 17u}) {
        Scene scene;
        AddWalk(scene.animation);
        scene.AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
        scene.PlayInFrames(0.0f, 1.0f, frames);
        // 20cm, 목표까지, 40cm다.
        CHECK(math::Abs(X(scene) - 240.0) < 1.0e-2);
        CHECK(scene.events.Began(0) && scene.events.Ended(0, MotionWarpWindowEnd::Reached));
        CHECK(scene.events.IsDone());
        CHECK(scene.Steps()[0].state.phase == MotionWarpWindowPhase::Waiting);
    }

    // 구간의 끝에서 시작하면 지나지 않는다. 시작에 닿기만 해도 지나지 않는다.
    Scene edge;
    AddWalk(edge.animation);
    edge.AddWindow(0.2f, 0.6f, settings, Vec3d(500.0, 0.0, 0.0));
    (void)edge.Play(0.0f, 0.2f);
    (void)edge.Play(0.6f, 1.0f);
    CHECK(math::Abs(X(edge) - 60.0) < 1.0e-3 && edge.events.IsDone());
}

TEST(MotionWarp_SectionsLeaveAndReenterWindows) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = MoveSettings(allocator);
    Scene scene;
    AddWalk(scene.animation);
    MotionWarpStep& step = scene.AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
    // 0–0.7을 지나고 0.1로 돌아와 다시 구간에 들어간다.
    const AnimationCompositionRange loop[] = {Range(0.0f, 0.7f), Range(0.1f, 0.4f)};
    (void)scene.PlayRanges(Span<const AnimationCompositionRange>(loop));
    CHECK(scene.events.Began(0) && scene.events.Ended(0, MotionWarpWindowEnd::Reached));
    CHECK(scene.events.Began(0) && scene.events.IsDone());
    CHECK(step.state.phase == MotionWarpWindowPhase::Active && step.state.startedAt == 0.2f);

    // 구간 안에서 자리만 옮기면 이어 간다. 시작한 자리보다 앞으로 가면 거기서 다시 시작한다.
    (void)scene.Play(0.5f, 0.55f);
    CHECK(scene.events.IsDone() && step.state.startedAt == 0.2f);
    step.state.startedAt = 0.4f;
    (void)scene.Play(0.3f, 0.35f);
    CHECK(scene.events.IsDone() && step.state.startedAt == 0.3f);

    // 다른 섹션으로 뛰면 벗어난 것이다.
    (void)scene.Play(0.8f, 0.9f);
    CHECK(scene.events.Ended(0, MotionWarpWindowEnd::Left) && scene.events.IsDone());

    // 역재생은 고치지 않는다. 구간의 앞으로 나가면 벗어난 것이다.
    (void)scene.Play(0.3f, 0.5f);
    CHECK(scene.events.Began(0));
    const double before = X(scene);
    (void)scene.Play(0.5f, 0.4f);
    CHECK(math::Abs(X(scene) - (before - 10.0)) < 1.0e-3 && scene.events.IsDone());
    (void)scene.Play(0.4f, 0.1f);
    CHECK(scene.events.Ended(0, MotionWarpWindowEnd::Left) && scene.events.IsDone());
    (void)scene.Play(0.9f, 0.3f);
    CHECK(scene.events.IsDone());
}

// 움직임을 쓰지 않은 진행이 같은 범위를 지나면 WarpRootMotion과 같은 까닭으로 끝난다.
TEST(MotionWarp_SettlingEndsWindowsWithoutMotion) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = MoveSettings(allocator);
    struct Case {
        AnimationCompositionRange ranges[2];
        bool ends;
        MotionWarpWindowEnd reason;
    };
    const Case cases[] = {
        {{Range(0.4f, 0.5f), Range(0.3f, 0.5f)}, false, MotionWarpWindowEnd::Left},
        {{Range(0.4f, 0.45f), Range(0.45f, 0.6f)}, true, MotionWarpWindowEnd::Reached},
        // 끝을 지난 뒤 다른 섹션으로 갔다.
        {{Range(0.4f, 0.7f), Range(0.0f, 0.1f)}, true, MotionWarpWindowEnd::Reached},
        // 끝에 닿지 않고 뒤의 섹션으로 갔다.
        {{Range(0.4f, 0.5f), Range(0.8f, 0.9f)}, true, MotionWarpWindowEnd::Left},
        {{Range(0.4f, 0.3f), Range(0.3f, 0.1f)}, true, MotionWarpWindowEnd::Left}};
    for (const Case& entry : cases) {
        Scene settled;
        Scene played;
        for (Scene* scene : {&settled, &played}) {
            AddWalk(scene->animation);
            scene->AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
            (void)scene->Play(0.0f, 0.4f);
            CHECK(scene->events.Began(0));
        }

        const Span<const AnimationCompositionRange> ranges(entry.ranges);
        SettleMotionWarpWindows(settled.Steps(), ranges, settled.events);
        (void)played.PlayRanges(ranges);
        for (Scene* scene : {&settled, &played}) {
            CHECK(!entry.ends || scene->events.Ended(0, entry.reason));
            CHECK(scene->events.IsDone());
            const MotionWarpWindowPhase phase = scene->Steps()[0].state.phase;
            CHECK((phase == MotionWarpWindowPhase::Waiting) == entry.ends);
        }

        // 이미 끝난 것은 다시 알리지 않는다.
        InterruptMotionWarpWindows(settled.Steps(), settled.events);
        CHECK(entry.ends || settled.events.Ended(0, MotionWarpWindowEnd::Interrupted));
        InterruptMotionWarpWindows(settled.Steps(), settled.events);
        CHECK(settled.events.IsDone());
    }

    // 지나지 않던 구간을 시작하지 않는다.
    Scene waiting;
    AddWalk(waiting.animation);
    waiting.AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
    const AnimationCompositionRange range = Range(0.0f, 0.4f);
    SettleMotionWarpWindows(waiting.Steps(), Span<const AnimationCompositionRange>(&range, 1),
                            waiting.events);
    CHECK(waiting.events.IsDone());
}

TEST(MotionWarp_DisabledWindowsStayOffUntilTheyEnd) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = MoveSettings(allocator);
    Scene scene;
    AddWalk(scene.animation);
    MotionWarpStep& step = scene.AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
    DisableMotionWarpWindow(scene.Steps(), 0, scene.events);
    CHECK(scene.events.IsDone() && step.state.phase == MotionWarpWindowPhase::Waiting);
    (void)scene.Play(0.1f, 0.3f);
    CHECK(scene.events.Began(0));
    DisableMotionWarpWindow(scene.Steps(), 0, scene.events);
    DisableMotionWarpWindow(scene.Steps(), 0, scene.events);
    CHECK(scene.events.Ended(0, MotionWarpWindowEnd::Disabled) && scene.events.IsDone());
    const double before = X(scene);
    // 목표를 다시 줘도 켜지지 않는다. 끝나도 다시 알리지 않는다.
    step.target.location = Vec3d(900.0, 0.0, 0.0);
    (void)scene.Play(0.3f, 0.5f);
    CHECK(math::Abs(X(scene) - (before + 20.0)) < 1.0e-3);
    (void)scene.Play(0.5f, 0.7f);
    CHECK(scene.events.IsDone() && step.state.phase == MotionWarpWindowPhase::Waiting);
    // 다시 들어오면 새 구간이다.
    (void)scene.Play(0.1f, 0.3f);
    CHECK(scene.events.Began(0) && step.state.phase == MotionWarpWindowPhase::Active);

    DisableMotionWarpWindow(scene.Steps(), 0, scene.events);
    CHECK(scene.events.Ended(0, MotionWarpWindowEnd::Disabled));
    InterruptMotionWarpWindows(scene.Steps(), scene.events);
    CHECK(scene.events.IsDone() && step.state.phase == MotionWarpWindowPhase::Waiting);
}

// 새로 들어서는 구간만 끈 채로 지난다. 시작과 끝을 알리지 않고, 벗어날 때까지 켜지지 않는다.
TEST(MotionWarp_DisabledEntry) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = MoveSettings(allocator);
    Scene scene;
    AddWalk(scene.animation);
    MotionWarpStep& step = scene.AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
    (void)scene.Play(0.1f, 0.3f);
    CHECK(scene.events.Began(0));
    step.target.disablesEntry = true;
    (void)scene.Play(0.3f, 0.5f);
    CHECK(step.changesMotion && step.state.phase == MotionWarpWindowPhase::Active);

    const AnimationCompositionRange again[] = {Range(0.5f, 0.7f), Range(0.1f, 0.4f)};
    (void)scene.PlayRanges(Span<const AnimationCompositionRange>(again));
    CHECK(scene.events.Ended(0, MotionWarpWindowEnd::Reached) && scene.events.IsDone() &&
          step.state.phase == MotionWarpWindowPhase::Disabled);
    step.target.disablesEntry = false;
    (void)scene.Play(0.4f, 0.5f);
    CHECK(!step.changesMotion && step.state.phase == MotionWarpWindowPhase::Disabled);
    (void)scene.Play(0.5f, 0.7f);
    CHECK(scene.events.IsDone() && step.state.phase == MotionWarpWindowPhase::Waiting);
    (void)scene.Play(0.1f, 0.3f);
    CHECK(scene.events.Began(0));
}

// 구간이 움직임을 정했는지를 알린다. 꺼진 구간은 범위가 여럿이어도, 벗어났다가 다시 들어와 켜지지
// 않았으면 정하지 않는다.
TEST(MotionWarp_ReportsWhetherWindowsChangedTheMotion) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = MoveSettings(allocator);
    const RootMotionScaleEventSettings scale;
    const auto changes = [&](float begin, float end, auto&& prepare) noexcept {
        Scene scene;
        AddWalk(scene.animation);
        MotionWarpStep& step = scene.AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
        prepare(step);
        (void)scene.Play(begin, end);
        return step.changesMotion;
    };
    const auto keep = [](MotionWarpStep&) noexcept {};
    CHECK(changes(0.1f, 0.3f, keep) && changes(0.3f, 0.4f, keep) && changes(0.1f, 0.7f, keep));
    CHECK(!changes(0.0f, 0.2f, keep) && !changes(0.6f, 0.7f, keep) && !changes(0.5f, 0.3f, keep));
    CHECK(!changes(0.1f, 0.3f, [](MotionWarpStep& step) noexcept { step.target.exists = false; }));
    CHECK(!changes(0.1f, 0.3f, [](MotionWarpStep& step) noexcept {
        step.target.mode = MotionWarpTargetMode::KeepAnimation;
    }));
    CHECK(changes(0.1f, 0.3f, [](MotionWarpStep& step) noexcept {
        step.target.mode = MotionWarpTargetMode::Hold;
    }));
    CHECK(changes(0.1f, 0.3f, [&](MotionWarpStep& step) noexcept {
        step.window.warp = nullptr;
        step.window.scale = &scale;
    }));

    Scene scene;
    AddWalk(scene.animation);
    MotionWarpStep& step = scene.AddWindow(0.2f, 0.6f, settings, Vec3d(200.0, 0.0, 0.0));
    (void)scene.Play(0.0f, 0.3f);
    CHECK(step.changesMotion);
    DisableMotionWarpWindow(scene.Steps(), 0, scene.events);
    // 구간 안에서 자리만 옮긴 두 범위다.
    const AnimationCompositionRange inside[] = {Range(0.3f, 0.4f), Range(0.45f, 0.5f)};
    (void)scene.PlayRanges(Span<const AnimationCompositionRange>(inside));
    CHECK(!step.changesMotion && step.state.phase == MotionWarpWindowPhase::Disabled);
    const AnimationCompositionRange again[] = {Range(0.5f, 0.7f), Range(0.1f, 0.4f)};
    (void)scene.PlayRanges(Span<const AnimationCompositionRange>(again));
    CHECK(step.changesMotion && step.state.phase == MotionWarpWindowPhase::Active);
}

TEST(MotionWarp_TargetsComeGoAndPause) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.rotationMethod = MotionWarpRotationMethod::Slerp;
    Scene scene;
    AddWalk(scene.animation);
    MotionWarpStep& step = scene.AddWindow(0.0f, 1.0f, settings, Vec3d(300.0, 0.0, 0.0), Yaw(80.0));
    step.target.exists = false;
    (void)scene.Play(0.0f, 0.2f);
    CHECK(scene.events.Began(0) && step.state.phase == MotionWarpWindowPhase::NoTarget);
    CHECK(math::Abs(X(scene) - 20.0) < 1.0e-3);
    step.target.exists = true;
    step.target.mode = MotionWarpTargetMode::KeepAnimation;
    (void)scene.Play(0.2f, 0.4f);
    CHECK(step.state.phase == MotionWarpWindowPhase::Paused);
    CHECK(math::Abs(X(scene) - 40.0) < 1.0e-3);
    step.target.mode = MotionWarpTargetMode::Hold;
    (void)scene.Play(0.4f, 0.5f);
    CHECK(math::Abs(X(scene) - 40.0) < 1.0e-3);
    CHECK(DegreesBetween(scene.ActorRotation(), Quatd::Identity()) < 1.0e-6);
    step.target.mode = MotionWarpTargetMode::Warp;
    (void)scene.Play(0.5f, 0.75f);
    CHECK(step.state.phase == MotionWarpWindowPhase::Active && step.state.startedAt == 0.5f);
    CHECK(DegreesBetween(scene.ActorRotation(), Yaw(40.0)) < 0.02);
    (void)scene.Play(0.75f, 1.0f);
    CHECK(Distance(scene.ActorLocation(), Vec3d(300.0, 0.0, 0.0)) < 1.0e-2);
    CHECK(scene.events.Ended(0, MotionWarpWindowEnd::Reached) && scene.events.IsDone());

    // 멈춘 구간은 맞추는 성분만 멈춘다.
    for (const bool movesOnly : {true, false}) {
        MotionWarpEventSettings part(allocator);
        part.warpTranslation = movesOnly;
        part.warpRotation = !movesOnly;
        Scene held;
        held.animation.Add(0.0f, Vec3d());
        held.animation.Add(1.0f, Vec3d(100.0, 0.0, 0.0), Rotator<double>(0.0, 40.0, 0.0));
        MotionWarpStep& hold = held.AddWindow(0.0f, 1.0f, part, Vec3d(300.0, 0.0, 0.0), Yaw(80.0));
        hold.target.mode = MotionWarpTargetMode::Hold;
        (void)held.Play(0.0f, 0.5f);
        CHECK(DegreesBetween(held.ActorRotation(), Yaw(movesOnly ? 20.0 : 0.0)) < 0.02);
        CHECK(math::Abs(X(held) - (movesOnly ? 0.0 : 50.0)) < 1.0e-2);
        // 역재생은 멈춘 구간에서도 애니메이션 그대로다.
        (void)held.Play(0.5f, 0.0f);
        CHECK(DegreesBetween(held.ActorRotation(), Yaw(movesOnly ? 0.0 : -20.0)) < 0.02);
    }

    // 목표가 한 번에 옮겨지면 다시 시작하고, 조금씩 움직이거나 따라가는 목표면 이어 간다.
    for (const bool follows : {false, true}) {
        Scene moving;
        moving.animation.Add(0.0f, Vec3d());
        MotionWarpStep& chase = moving.AddWindow(0.0f, 1.0f, settings, Vec3d(100.0, 0.0, 0.0));
        chase.target.follows = follows;
        (void)moving.Play(0.0f, 0.2f);
        chase.target.location.x += 0.9;
        (void)moving.Play(0.2f, 0.4f);
        chase.target.location.x += 0.9;
        (void)moving.Play(0.4f, 0.5f);
        CHECK(chase.state.startedAt == 0.0f);
        chase.target.location.x += 50.0;
        (void)moving.Play(0.5f, 0.6f);
        CHECK(chase.state.startedAt == (follows ? 0.0f : 0.5f));
        (void)moving.Play(0.6f, 1.0f);
        CHECK(Distance(moving.ActorLocation(), chase.target.location) < 1.0e-2);
    }
}

TEST(MotionWarp_OverlappingWindowsUseTheAnimatedMotion) {
    SystemAllocator allocator;
    const MotionWarpEventSettings move = MoveSettings(allocator);
    MotionWarpEventSettings turn(allocator);
    turn.warpTranslation = false;
    Scene scene;
    AddWalk(scene.animation);
    // 이동과 회전을 저마다 맞추고, 같은 것을 맞추는 구간이 둘이면 뒤의 것이 이긴다.
    scene.AddWindow(0.0f, 1.0f, turn, Vec3d(), Yaw(-30.0));
    scene.AddWindow(0.0f, 1.0f, move, Vec3d(-900.0, 0.0, 0.0));
    scene.AddWindow(0.0f, 1.0f, move, Vec3d(150.0, 60.0, 0.0));
    scene.AddWindow(0.0f, 1.0f, turn, Vec3d(), Yaw(70.0));
    scene.PlayInFrames(0.0f, 1.0f, 9);
    CHECK(Distance(scene.ActorLocation(), Vec3d(150.0, 60.0, 0.0)) < 1.0e-2);
    CHECK(DegreesBetween(scene.ActorRotation(), Yaw(70.0)) < 0.02);
}

// 구간 안의 섹션을 한 진행에 여러 번 돌아도 한 번 시작한 구간이고, 끝까지 가면 닿는다.
TEST(MotionWarp_LoopingInsideAWindowKeepsGoing) {
    SystemAllocator allocator;
    const MotionWarpEventSettings settings = MoveSettings(allocator);
    Scene scene;
    AddWalk(scene.animation);
    MotionWarpStep& step = scene.AddWindow(0.2f, 0.8f, settings, Vec3d(400.0, 0.0, 0.0));
    const AnimationCompositionRange loop[] = {Range(0.25f, 0.6f), Range(0.3f, 0.6f),
                                              Range(0.3f, 0.6f), Range(0.3f, 0.5f)};
    (void)scene.PlayRanges(Span<const AnimationCompositionRange>(loop));
    CHECK(scene.events.Began(0) && scene.events.IsDone() && step.state.startedAt == 0.25f);
    CHECK(X(scene) < 400.0);
    (void)scene.Play(0.5f, 0.8f);
    CHECK(math::Abs(X(scene) - 400.0) < 1.0e-2);
    CHECK(scene.events.Ended(0, MotionWarpWindowEnd::Reached) && scene.events.IsDone());
}

TEST(MotionWarp_ScalesApplyWhereNothingIsWarped) {
    SystemAllocator allocator;
    const MotionWarpEventSettings move = MoveSettings(allocator);
    MotionWarpEventSettings turn(allocator);
    turn.warpTranslation = false;
    RootMotionScaleEventSettings scale;
    scale.scale = Vec3(3.0f, 2.0f, 1.0f);
    Scene scene;
    AddWalk(scene.animation);
    scene.translationScale = 2.0;
    // 0–0.2 그대로, 0.2–0.4 축마다 배율, 0.4–0.6 회전만, 0.6–1 목표에 맞춤.
    scene.AddScale(0.2f, 0.4f, scale);
    scene.AddWindow(0.4f, 0.6f, turn, Vec3d(), Quatd::Identity());
    scene.AddWindow(0.6f, 1.0f, move, Vec3d(500.0, 0.0, 0.0));
    (void)scene.Play(0.0f, 0.2f);
    CHECK(math::Abs(X(scene) - 40.0) < 1.0e-2);
    (void)scene.Play(0.2f, 0.4f);
    CHECK(math::Abs(X(scene) - 160.0) < 1.0e-2);
    CHECK(scene.events.Began(0) && scene.events.Ended(0, MotionWarpWindowEnd::Reached));
    (void)scene.Play(0.4f, 0.6f);
    CHECK(math::Abs(X(scene) - 200.0) < 1.0e-2);
    (void)scene.Play(0.6f, 1.0f);
    CHECK(math::Abs(X(scene) - 500.0) < 1.0e-2);

    // 겹치면 앞의 결과에 곱한다. 맞춘 이동에도 뒤의 배율을 곱한다.
    Scene twice;
    AddWalk(twice.animation);
    twice.AddScale(0.0f, 0.5f, scale);
    twice.AddScale(0.0f, 0.5f, scale);
    twice.AddWindow(0.5f, 1.0f, move, Vec3d(500.0, 0.0, 0.0));
    twice.AddScale(0.5f, 1.0f, scale);
    (void)twice.Play(0.0f, 0.5f);
    CHECK(math::Abs(X(twice) - 450.0) < 1.0e-2);
    (void)twice.Play(0.5f, 1.0f);
    CHECK(math::Abs(X(twice) - 600.0) < 1.0e-2);

    // 끈 배율 구간은 곱하지 않고, 역재생에도 이동 배율은 곱한다.
    Scene off;
    AddWalk(off.animation);
    off.translationScale = 2.0;
    off.AddScale(0.0f, 1.0f, scale);
    (void)off.Play(0.0f, 0.1f);
    CHECK(math::Abs(X(off) - 60.0) < 1.0e-2);
    DisableMotionWarpWindow(off.Steps(), 0, off.events);
    (void)off.Play(0.1f, 0.2f);
    CHECK(math::Abs(X(off) - 80.0) < 1.0e-2);
    (void)off.Play(0.2f, 0.1f);
    CHECK(math::Abs(X(off) - 60.0) < 1.0e-2);
}

// 구간을 지나지 않으면 애니메이션의 이동이 비트까지 그대로다. 회전은 길이를 1로 맞추는 오차만
// 다르다. 구간을 다 지난 뒤에도 상태를 되돌리면 비트까지 같은 값이 다시 나온다.
TEST(MotionWarp_IsExactAndRepeatable) {
    SystemAllocator allocator;
    MotionWarpEventSettings settings(allocator);
    settings.rotationType = MotionWarpRotationType::Facing;
    settings.rotationPace.endRatio = 0.7f;
    Scene scene;
    scene.animation.Add(0.0f, Vec3d());
    scene.animation.Add(0.6f, Vec3d(70.0, 12.0, 3.0), Rotator<double>(5.0, 33.0, 0.0));
    scene.animation.Add(1.0f, Vec3d(90.0, -20.0, 0.0), Rotator<double>(0.0, 80.0, 0.0));
    scene.AddWindow(0.5f, 1.0f, settings, Vec3d(210.0, 77.0, 0.0));
    const Transform3f plain = scene.animation.ExtractMotion(0.1f, 0.3f);
    const Transform3f moved = scene.Play(0.1f, 0.3f);
    CHECK(moved.translation == plain.translation);
    CHECK(moved.rotation.Equals(plain.rotation, 1.0e-6f));

    (void)scene.Play(0.3f, 0.7f);
    const MotionWarpWindowState saved = scene.Steps()[0].state;
    const Transform actor = scene.actor;
    const Transform component = scene.component;
    const Transform3f first = scene.Play(0.7f, 0.85f);
    const auto playAgain = [&]() noexcept {
        scene.actor = actor;
        scene.component = component;
        return scene.Play(0.7f, 0.85f);
    };
    (void)scene.Play(0.85f, 1.0f);
    // 상태를 되돌리지 않으면 여기서 새로 시작한 구간이라 다르게 나눈다.
    const Transform3f fresh = playAgain();
    CHECK(!fresh.rotation.Equals(first.rotation, 1.0e-3f));
    (void)scene.Play(0.85f, 1.0f);
    scene.Steps()[0].state = saved;
    const Transform3f again = playAgain();
    CHECK(first.translation == again.translation && first.rotation == again.rotation);
}

TEST(MotionWarp_PassesWindowLooksAtForwardRanges) {
    MotionWarpWindow window;
    window.start = 0.2f;
    window.end = 0.6f;
    const auto passes = [&](float begin, float end) noexcept {
        const AnimationCompositionRange range = Range(begin, end);
        return PassesMotionWarpWindow(window, Span<const AnimationCompositionRange>(&range, 1));
    };
    CHECK(passes(0.0f, 0.3f) && passes(0.3f, 0.4f) && passes(0.5f, 0.9f) && passes(0.0f, 1.0f));
    CHECK(!passes(0.0f, 0.2f) && !passes(0.6f, 0.9f) && !passes(0.5f, 0.3f));
    CHECK(!passes(0.4f, 0.4f) && !PassesMotionWarpWindow(window, {}));
}

// 지나던 구간은 벗어났다가 다시 들어설 때만 새로 들어서는 것이다.
TEST(MotionWarp_EntersWindowFollowsRanges) {
    using Phase = MotionWarpWindowPhase;
    struct Case {
        Phase phase;
        bool isDisabledAhead;
        AnimationCompositionRange ranges[2];
        bool enters;
    };
    const Case cases[] = {{Phase::Waiting, false, {Range(0.1f, 0.3f), Range(0.3f, 0.4f)}, true},
                          {Phase::Waiting, false, {Range(0.0f, 0.1f), Range(0.7f, 0.9f)}, false},
                          {Phase::Active, false, {Range(0.3f, 0.4f), Range(0.25f, 0.5f)}, false},
                          {Phase::Disabled, false, {Range(0.3f, 0.4f), Range(0.4f, 0.5f)}, false},
                          // 끝까지 간 뒤 되돌아왔다.
                          {Phase::Disabled, false, {Range(0.3f, 0.7f), Range(0.1f, 0.4f)}, true},
                          {Phase::Disabled, false, {Range(0.3f, 0.7f), Range(0.7f, 0.9f)}, false},
                          // 구간 앞으로 자리를 옮겼다.
                          {Phase::Disabled, false, {Range(0.1f, 0.3f), Range(0.3f, 0.4f)}, true},
                          // 뒤로 재생해 벗어났다.
                          {Phase::Disabled, false, {Range(0.3f, 0.1f), Range(0.1f, 0.3f)}, true},
                          // 미리 끈 구간은 처음 들어설 때 꺼져 있다.
                          {Phase::Disabled, true, {Range(0.1f, 0.3f), Range(0.3f, 0.5f)}, false},
                          {Phase::Disabled, true, {Range(0.1f, 0.7f), Range(0.1f, 0.3f)}, true}};
    for (const Case& entry : cases) {
        MotionWarpStep step;
        step.window.start = 0.2f;
        step.window.end = 0.6f;
        step.state.phase = entry.phase;
        step.state.isDisabledAhead = entry.isDisabledAhead;
        CHECK(EntersMotionWarpWindow(step, Span<const AnimationCompositionRange>(entry.ranges)) ==
              entry.enters);
    }
}

} // namespace motion_warp_window_tests_file
