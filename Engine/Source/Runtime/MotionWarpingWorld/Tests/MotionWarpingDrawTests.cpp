#include "MotionWarpingScene.h"

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringBuilder.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>

#include <Base/InitializerList.h>

// 콘솔 변수와 디버그 표시의 시험이다(Docs/Design/MotionWarping 4.5, 4.7절).
namespace rocks::test {
namespace motion_warping_draw_tests_file {

using namespace motion_warping_fixture;

constexpr Vec3 Forward(Speed* CompositionLength, 0.0f, 0.0f);
constexpr Vec3d Ledge(120.0, 40.0, 30.0);
constexpr double StepLength = Speed * StepSeconds;
constexpr double PathStart = Speed * static_cast<double>(WindowStart);
// 구간의 가운데까지 도는 프레임 수다. 그 가운데 둘이 구간을 지난다.
constexpr int StepsToMiddle = 4;
// 기본 1초가 넘는 프레임 수다.
constexpr int ExpirySteps = 9;
constexpr usize LinesPerStep = 2;
// 축 셋과 가야 할 자리까지의 선이다.
constexpr usize LinesPerTarget = 4;

// 그리는 World에서 "Ledge" 구간 하나를 재생한다.
struct DrawScene : WarpScene {
    explicit DrawScene(bool draws = true) noexcept {
        const WorldSubsystemType subsystems[] = {LineBatchSubsystem::Type(),
                                                 DebugTextSubsystem::Type()};
        ready = ready && settings.context->CompleteStartup() && settings.context->Sync() &&
                StartWorld([&](WorldDesc& desc) noexcept { desc.subsystems = subsystems; }) &&
                Warping([&](MotionWarpingComponent& c) noexcept { c.SetDrawsWarps(draws); });
    }

    template <class Edit>
    bool Start(Edit&& edit) noexcept {
        MutableComposition made = Travel(Forward, {{"Ledge"}});
        if (!made) {
            return false;
        }

        edit(*made->events[0].settings.Get<MotionWarpEventSettings>());
        return Apply(Attack, Move(made)) && !Play(Attack).IsNull();
    }

    bool Start() noexcept {
        return Start([](MotionWarpEventSettings&) noexcept {});
    }

    bool Console(StringView line) noexcept {
        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = settings.context->ExecuteConsoleLine(line, {});
        return executed && executed.Value() == config::ConsoleLineResult::Queued &&
               settings.context->Sync().IsOk();
    }

    // 지금 그려지는 선이다. 다음 부름까지 유효하다.
    Span<const BatchedLine> Lines() noexcept {
        const DebugDrawView view;
        auto* const lines = Current().GetSubsystem<LineBatchSubsystem>();
        lines->DrawSources(&view);
        return lines->SourceBatcher().Lines();
    }

    bool HasLine(const Vec3d& start, const Vec3d& end, Color color) noexcept {
        for (const BatchedLine& line : Lines()) {
            if (IsNear(line.start, start) && IsNear(line.end, end) && line.color == color &&
                line.depthGroup == DebugDepthGroup::Foreground) {
                return true;
            }
        }

        return false;
    }

    const DebugTextBatch& Texts() noexcept {
        const DebugDrawView view;
        auto* const texts = Current().GetSubsystem<DebugTextSubsystem>();
        texts->DrawSources(&view);
        return texts->SourceBatch();
    }

    // 글자가 text 하나뿐인지다.
    bool Shows(StringView text, const Vec3d& at, Color color) noexcept {
        const DebugTextBatch& batch = Texts();
        return batch.Labels().Size() == 1 && batch.TextOf(batch.Labels()[0]) == text &&
               IsNear(batch.Labels()[0].location, at) && batch.Labels()[0].color == color;
    }

    bool ShowsDistance(double distance) noexcept {
        char buffer[64];
        FixedStringBuilder text(buffer);
        (void)text.AppendFormat("Ledge: {:.1f} cm left", distance);
        return Shows(text.View(), Ledge, Color::Yellow());
    }
};

Vec3d AlongX(double x) noexcept {
    return Vec3d(x, 0.0, 0.0);
}

// 끄면 애니메이션 그대로 움직이고 알림도 없다. 구간 안에서 껐다 켜면 남은 부분에서 맞춘다. 출시
// 빌드에는 치트 변수가 없으므로 끌 수 없다.
TEST(MotionWarpingDraw_EnabledVariable) {
    if constexpr (IsReleaseBuild) {
        DrawScene scene;
        REQUIRE(scene.ready && !scene.Console("motion_warping.enabled false"));
        REQUIRE(scene.SetTarget("Ledge", Ledge) && scene.Start());
        scene.Run(StepsToEnd);
        CHECK(IsNear(scene.Location(), Ledge));
        return;
    }

    DrawScene off;
    REQUIRE(off.ready && off.Console("motion_warping.enabled false"));
    REQUIRE(off.SetTarget("Ledge", Ledge) && off.Start());
    off.Run(StepsToEnd);
    CHECK(IsNear(off.Location(), AlongX(StepLength * StepsToEnd)));
    CHECK(off.notices.Is(""));

    DrawScene again;
    REQUIRE(again.ready && again.SetTarget("Ledge", Ledge) && again.Start());
    again.Run(StepsToMiddle);
    const Vec3d middle = again.Location();
    REQUIRE(again.Console("motion_warping.enabled false"));
    again.Run(1);
    CHECK(IsNear(again.Location(), middle + AlongX(StepLength)));
    REQUIRE(again.Console("motion_warping.enabled true"));
    again.Run(1);
    CHECK(IsNear(again.Location(), Ledge));
    CHECK(again.notices.Is("UBUUE") && again.notices.EndsWith(MotionWarpWindowEnd::Reached));

    // 끈 채로 구간을 벗어나도 끝을 알린다.
    DrawScene left;
    REQUIRE(left.ready && left.SetTarget("Ledge", Ledge) && left.Start());
    left.Run(StepsToMiddle);
    REQUIRE(left.Console("motion_warping.enabled false"));
    left.Run(StepsToEnd - StepsToMiddle);
    CHECK(left.notices.Is("UBUE") && left.notices.EndsWith(MotionWarpWindowEnd::Reached));

    // 끈 동안에는 규칙을 보지 않으므로, 켠 뒤에는 끄기 전의 답에 이어 margin을 쓰지 않는다.
    constexpr double Limit = 300.0;
    DrawScene ruled;
    REQUIRE(ruled.ready && ruled.SetTarget("Ledge", Ledge));
    const ObjectHandle door = ruled.AddMarker(Vec3d());
    MotionWarpCondition far;
    far.value = Limit;
    far.margin = 20.0;
    far.measuresComponent = true;
    far.component = WeakObjectRef<SceneComponent>(door);
    REQUIRE(!door.IsNull() && ruled.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.AddTargetRule(ruled.N("Ledge"), MotionWarpRuleEffect::Hold,
                              Span<const MotionWarpCondition>(&far, 1))
                  .IsOk());
    }) && ruled.Start());
    ruled.Run(StepsToMiddle - 1);
    const Vec3d held = ruled.Location();
    REQUIRE(ruled.Place(door, held + AlongX(Limit + 5.0)));
    ruled.Run(1);
    CHECK(IsNear(ruled.Location(), held));
    REQUIRE(ruled.Console("motion_warping.enabled false"));
    ruled.Run(1);
    REQUIRE(ruled.Console("motion_warping.enabled true") &&
            ruled.Place(door, ruled.Location() + AlongX(Limit - 10.0)));
    ruled.Run(1);
    CHECK(IsNear(ruled.Location(), Ledge));
}

#if ROCKS_DEBUG_DRAWING

// 빨간 길은 애니메이션을, 초록 길은 실제로 움직인 자리를 잇는다.
TEST(MotionWarpingDraw_PathAndTarget) {
    DrawScene scene;
    REQUIRE(scene.ready && scene.SetTarget("Ledge", Ledge, 90.0) && scene.Start());
    scene.Run(StepsToMiddle - 2);
    CHECK(scene.Lines().IsEmpty() && scene.Texts().Labels().IsEmpty());

    scene.Run(1);
    const Vec3d first = scene.Location();
    CHECK(scene.HasLine(AlongX(PathStart), AlongX(PathStart + StepLength), Color::Red()));
    CHECK(scene.HasLine(AlongX(PathStart), first, Color::Green()));
    scene.Run(1);
    const Vec3d second = scene.Location();
    CHECK(scene.HasLine(AlongX(PathStart + StepLength), AlongX(PathStart + 2.0 * StepLength),
                        Color::Red()));
    CHECK(scene.HasLine(first, second, Color::Green()));
    CHECK(scene.HasLine(second, Ledge, Color::Yellow()));
    CHECK(scene.HasLine(Ledge, Ledge + Vec3d(0.0, 20.0, 0.0), Color::Red()));
    CHECK(scene.HasLine(Ledge, Ledge + Vec3d(0.0, 0.0, 20.0), Color::Blue()));
    CHECK(scene.Lines().Size() == 2 * LinesPerStep + LinesPerTarget);
    CHECK(scene.ShowsDistance((Ledge - second).Length()));

    // World가 멈춘 동안에는 목표도 그대로 보인다.
    scene.Current().Clock().SetPaused(true);
    scene.Run(ExpirySteps);
    CHECK(scene.Lines().Size() == 2 * LinesPerStep + LinesPerTarget);
    CHECK(scene.ShowsDistance((Ledge - second).Length()));
    scene.Current().Clock().SetPaused(false);

    // 구간을 벗어나면 목표는 바로 사라지고 길만 남는다.
    scene.Run(StepsToEnd - StepsToMiddle);
    CHECK(IsNear(scene.Location(), Ledge));
    CHECK(scene.Lines().Size() == 4 * LinesPerStep && scene.Texts().Labels().IsEmpty());

    // 끄면 모두 사라진다.
    CHECK(scene.Warping([](MotionWarpingComponent& c) noexcept { c.SetDrawsWarps(false); }));
    CHECK(scene.Lines().IsEmpty());
}

// 기준점이 본이면 본이 아니라 root가 가야 할 자리까지 잇는다.
TEST(MotionWarpingDraw_GoalOfPointBone) {
    DrawScene scene;
    REQUIRE(scene.ready && scene.SetTarget("Ledge", Ledge) &&
            scene.Start([&](MotionWarpEventSettings& settings) noexcept {
                settings.pointSource = MotionWarpPointSource::Bone;
                settings.pointBone = scene.N("arm");
            }));
    scene.Run(StepsToMiddle);
    const Vec3d goal = Ledge - Vec3d(PlayedArm, 0.0, 0.0);
    CHECK(scene.HasLine(scene.Location(), goal, Color::Yellow()));
    CHECK(scene.ShowsDistance((goal - scene.Location()).Length()));
    scene.Run(StepsToEnd - StepsToMiddle);
    CHECK(IsNear(scene.Location(), goal));
}

// 막히거나 옮겨지면 초록 길이 끊기고, 빨간 길은 그대로 이어진다.
TEST(MotionWarpingDraw_BlockedAdvance) {
    DrawScene scene;
    REQUIRE(scene.ready && scene.SetTarget("Ledge", Ledge) && scene.Start());
    scene.Run(StepsToMiddle);
    const Vec3d blocked(30.0, -10.0, 0.0);
    REQUIRE(scene.Place(scene.runner.mesh, blocked));
    scene.Run(1);
    CHECK(scene.HasLine(blocked, scene.Location(), Color::Green()));
    CHECK(scene.HasLine(AlongX(PathStart + 2.0 * StepLength), AlongX(PathStart + 3.0 * StepLength),
                        Color::Red()));
}

// 규칙이 지나던 구간을 끈 프레임에도 빨간 길은 앞에서 이어진다.
TEST(MotionWarpingDraw_DisabledByRule) {
    DrawScene scene;
    REQUIRE(scene.ready && scene.SetTarget("Ledge", Ledge) && scene.Start());
    scene.Run(StepsToMiddle);
    const MotionWarpCondition always;
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.AddTargetRule(scene.N("Ledge"), MotionWarpRuleEffect::DisableWindow,
                              Span<const MotionWarpCondition>(&always, 1))
                  .IsOk());
    }));
    scene.Run(1);
    CHECK(scene.HasLine(AlongX(PathStart + 2.0 * StepLength), AlongX(PathStart + 3.0 * StepLength),
                        Color::Red()));
}

// 다른 재생이 구간을 지나면 빨간 길도 그 자리에서 새로 시작한다.
TEST(MotionWarpingDraw_NewPath) {
    DrawScene scene;
    REQUIRE(scene.ready && scene.SetTarget("Ledge", Ledge) && scene.Start());
    scene.Run(StepsToMiddle);
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToMiddle - 2);
    const Vec3d start = scene.Location();
    scene.Run(1);
    CHECK(scene.HasLine(start, start + AlongX(StepLength), Color::Red()));
    CHECK(scene.HasLine(start, scene.Location(), Color::Green()));
}

TEST(MotionWarpingDraw_OldPathsDisappear) {
    DrawScene scene;
    REQUIRE(scene.ready && scene.SetTarget("Ledge", Ledge) && scene.Start());
    scene.Run(StepsToEnd);
    scene.Current().Clock().SetPaused(true);
    scene.Run(ExpirySteps);
    CHECK(scene.Lines().Size() == 4 * LinesPerStep);
    scene.Current().Clock().SetPaused(false);
    scene.Run(ExpirySteps);
    CHECK(scene.Lines().IsEmpty());

    // 0이면 마지막 진행만 보인다.
    DrawScene last;
    REQUIRE(last.ready && last.Console("motion_warping.debug_draw_ms 0"));
    REQUIRE(last.SetTarget("Ledge", Ledge) && last.Start());
    last.Run(StepsToMiddle);
    CHECK(last.Lines().Size() == LinesPerStep + LinesPerTarget);
    CHECK(!last.Console("motion_warping.debug_draw_ms -1"));
}

TEST(MotionWarpingDraw_EveryComponentByVariable) {
    DrawScene scene(false);
    REQUIRE(scene.ready && scene.SetTarget("Ledge", Ledge) && scene.Start());
    scene.Run(StepsToMiddle - 1);
    CHECK(scene.Lines().IsEmpty());
    REQUIRE(scene.Console("motion_warping.debug_draw true"));
    scene.Run(1);
    CHECK(scene.Lines().Size() == LinesPerStep + LinesPerTarget);
    REQUIRE(scene.Console("motion_warping.debug_draw false"));
    CHECK(scene.Lines().IsEmpty() && scene.Texts().Labels().IsEmpty());
}

// 맞추지 못하는 구간은 까닭을 적는다.
TEST(MotionWarpingDraw_TargetTexts) {
    DrawScene missing;
    REQUIRE(missing.ready && missing.Start());
    missing.Run(StepsToMiddle);
    CHECK(missing.Shows("Warp windows without a target: Ledge", missing.Location(), Color::Red()));
    CHECK(missing.Lines().Size() == 2 * LinesPerStep);

    DrawScene several;
    REQUIRE(several.ready &&
            several.Apply(Attack, several.Travel(Forward, {{"Ledge"}, {"Door"}})) &&
            !several.Play(Attack).IsNull());
    several.Run(StepsToMiddle);
    CHECK(several.Shows("Warp windows without a target: Ledge, Door", several.Location(),
                        Color::Red()));

    DrawScene held;
    MotionWarpTarget target;
    target.name = held.N("Ledge");
    target.location = Ledge;
    target.mode = MotionWarpTargetMode::Hold;
    bool isSet = false;
    REQUIRE(held.ready && held.Warping([&](MotionWarpingComponent& c) noexcept {
        isSet = c.SetTarget(target).IsOk();
    }) && isSet &&
            held.Start());
    held.Run(StepsToMiddle);
    CHECK(held.Shows("Ledge: not warping", Ledge, Color::White()));

    DrawScene paused;
    const MotionWarpCondition always;
    REQUIRE(paused.ready && paused.SetTarget("Ledge", Ledge) &&
            paused.Warping([&](MotionWarpingComponent& c) noexcept {
                CHECK(c.AddTargetRule(paused.N("Ledge"), MotionWarpRuleEffect::KeepAnimation,
                                      Span<const MotionWarpCondition>(&always, 1))
                          .IsOk());
            }) &&
            paused.Start());
    paused.Run(StepsToMiddle);
    CHECK(paused.Shows("Ledge: paused by a rule", Ledge, Color::White()));

    DrawScene turning;
    REQUIRE(turning.ready && turning.SetTarget("Ledge", Ledge, 90.0) &&
            turning.Start([](MotionWarpEventSettings& settings) noexcept {
                settings.warpTranslation = false;
            }));
    turning.Run(StepsToMiddle);
    CHECK(turning.Shows("Ledge: turning", Ledge, Color::Yellow()));

    DrawScene flat;
    REQUIRE(flat.ready && flat.SetTarget("Ledge", Ledge) &&
            flat.Start(
                [](MotionWarpEventSettings& settings) noexcept { settings.ignoreHeight = true; }));
    flat.Run(StepsToMiddle);
    Vec3d left = Ledge - flat.Location();
    left.z = 0.0;
    CHECK(flat.ShowsDistance(left.Length()));
}

// 모두 섞는 방식이면 이번에 전체를 대신한 재생의 목표만 보인다. 먼저 맞추던 재생의 구간은 끝나지
// 않았지만 쓰지 않는다.
TEST(MotionWarpingDraw_ReplacedPlayback) {
    DrawScene scene;
    REQUIRE(scene.ready);
    scene.SetMode(Mode::Everything);
    REQUIRE(scene.PlayMovingClip() &&
            scene.Apply(Attack, scene.Travel(Forward, {{"Door", WindowStart, 1.5f}})) &&
            scene.Apply(Wave, scene.Travel(Forward, {{"Ledge"}}, "Face", "Mouth")) &&
            scene.SetTarget("Ledge", Ledge) && scene.SetTarget("Door", Vec3d(-60.0, 80.0, 0.0)));
    const auto showsOnly = [&](StringView name) noexcept {
        const DebugTextBatch& batch = scene.Texts();
        return batch.Labels().Size() == 1 && batch.TextOf(batch.Labels()[0]).StartsWith(name);
    };
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToMiddle);
    CHECK(showsOnly("Door: "));
    REQUIRE(!scene.Play(Wave).IsNull());
    scene.Run(StepsToMiddle);
    CHECK(showsOnly("Ledge: "));
}

// 구간을 끄거나 메시가 사라지면 목표도 사라진다.
TEST(MotionWarpingDraw_ClosedWindows) {
    DrawScene disabled;
    REQUIRE(disabled.ready && disabled.SetTarget("Ledge", Ledge) && disabled.Start());
    disabled.Run(StepsToMiddle);
    CHECK(disabled.Warping([](MotionWarpingComponent& c) noexcept { c.DisableActiveWindows(); }));
    CHECK(disabled.Lines().Size() == 2 * LinesPerStep && disabled.Texts().Labels().IsEmpty());

    DrawScene removed;
    REQUIRE(removed.ready && removed.SetTarget("Ledge", Ledge) && removed.Start());
    removed.Run(StepsToMiddle);
    REQUIRE(removed.Current().DestroyComponent(removed.runner.mesh));
    removed.Run(1);
    CHECK(removed.Lines().Size() == 2 * LinesPerStep && removed.Texts().Labels().IsEmpty());
}

#endif

} // namespace motion_warping_draw_tests_file
} // namespace rocks::test
