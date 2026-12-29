#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewClock.h"
#include "AnimationBlendPreviewTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Slider.h>

#include <Base/InitializerList.h>

// 블렌드 창의 미리 보기가 재생하는 것이다(Docs/Design/AnimationBlend 10.7.2, 10.11.4절): 방향과
// 반복, 한 프레임, 눈금 막대, 완화, root motion, 이벤트, 단축키.
namespace animation_blend_preview_play_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_preview_test_support;

namespace {

using inspector_rows_test_support::HasText;
using Command = AnimationPreviewCommand;

constexpr double StepSeconds = AnimationPreviewClock::StepSeconds;

// element의 요소 좌표 local이 놓인 창 좌표다.
Vec2 ScreenAt(const ui::Element& element, Vec2 local) noexcept {
    return element.GetGeometry().render.Apply(local);
}

Vec2 CenterOf(const ui::Element& element) noexcept {
    return ScreenAt(element, element.GetGeometry().size * 0.5f);
}

// 눈금 막대에서 자리 position의 창 좌표다. 양 끝에는 손잡이의 자리가 있다.
Vec2 BarAt(const ui::Slider& bar, double position) noexcept {
    constexpr float Inset = 8.0f;
    const Vec2 size = bar.GetGeometry().size;
    const float along = static_cast<float>(position) * (size.x - 2.0f * Inset);
    return ScreenAt(bar, Vec2(Inset + along, size.y * 0.5f));
}

bool StepBy(BlendPreviewBench& bench, int32 frames) noexcept {
    for (int32 frame = 0; frame < frames; ++frame) {
        if (!bench.Step()) {
            return false;
        }
    }

    return true;
}

// 키를 눌렀다 놓고 장면까지 간다. 시간은 보내지 않는다.
bool Press(BlendPreviewBench& bench, input::Key key) noexcept {
    return bench.screen.Key(key) && bench.screen.Key(key, false) && bench.Step(0.0);
}

// 창의 재생 단축키가 모두 듣는지다. 끝나면 처음에 멈춰 있다. viewport에 초점이 있으면 화살표는
// 카메라를 옮긴다.
bool KeysWork(BlendPreviewBench& bench, bool movesCamera = false) noexcept {
    const bool wasPlaying = bench.Preview().IsPlaying();
    if (!Press(bench, input::Key::Space) || bench.Preview().IsPlaying() == wasPlaying ||
        !Press(bench, input::Key::End) || !bench.IsAt(1.0) || bench.Preview().IsPlaying() ||
        !Press(bench, input::Key::Left) || !bench.IsAt(movesCamera ? 1.0 : 1.0 - StepSeconds) ||
        !Press(bench, input::Key::Home) || !bench.IsAt(0.0) || !Press(bench, input::Key::Right) ||
        !bench.IsAt(movesCamera ? 0.0 : StepSeconds)) {
        return false;
    }

    return Press(bench, input::Key::Home);
}

} // namespace

// 방향 단추는 그 방향으로 가게 하고, 그 방향으로 가는 중이면 멈춘다.
TEST(EditorAnimation_BlendPreviewPlaysBothWays) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(0.0));
    REQUIRE(StepBy(bench, 4));
    CHECK(bench.IsAt(4.0 * PlayFrame));

    REQUIRE(bench.Run(Command::PlayReverse) && bench.Step());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(3.0 * PlayFrame));
    REQUIRE(bench.Run(Command::PlayReverse) && bench.Step());
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(3.0 * PlayFrame));
    // Space는 마지막 방향으로 간다.
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step());
    CHECK(bench.IsAt(2.0 * PlayFrame));
    REQUIRE(bench.Run(Command::PlayForward) && bench.Step());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(3.0 * PlayFrame));
    REQUIRE(bench.Run(Command::PlayForward) && bench.Step());
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(3.0 * PlayFrame));

    CHECK(ShowsAs(bench.Preview().PositionText(), "0.09 / 1.00 s"));
    CHECK(bench.Preview().PositionToolTip().IsEmpty());
}

// 반복을 끄면 끝에 닿은 다음 프레임에 멈추고, 다시 누르면 반대쪽 끝에서 시작한다.
TEST(EditorAnimation_BlendPreviewStopsAtTheEnd) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.IsChecked(Command::Loop) && bench.Run(Command::Loop));
    CHECK(!bench.IsChecked(Command::Loop));
    REQUIRE(bench.SeekTo(1.0 - PlayFrame * 0.5) && bench.Run(Command::PlayForward) && bench.Step());
    CHECK(bench.IsAt(1.0));
    REQUIRE(bench.Step());
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(1.0));
    REQUIRE(bench.Run(Command::PlayForward) && bench.Step());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(PlayFrame));

    REQUIRE(bench.SeekTo(PlayFrame * 0.5) && bench.Run(Command::PlayReverse) && bench.Step());
    CHECK(bench.IsAt(0.0));
    REQUIRE(bench.Step());
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(0.0));
    REQUIRE(bench.Run(Command::PlayReverse) && bench.Step());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(1.0 - PlayFrame));

    // 반복이면 이어 간다.
    REQUIRE(bench.Run(Command::Loop) && bench.SeekTo(1.0 - PlayFrame * 0.5) &&
            bench.Run(Command::PlayForward) && bench.Step());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(PlayFrame * 0.5));
}

TEST(EditorAnimation_BlendPreviewStepsAndJumps) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5) && bench.Run(Command::PlayPause));
    // 한 프레임을 누르면 멈춘다. 장면이 돌기 전에 두 번 누르면 두 프레임이다.
    REQUIRE(bench.Run(Command::StepForward) && bench.Run(Command::StepForward));
    CHECK(IsNear(bench.Preview().Position(), 0.5 + 2.0 * StepSeconds));
    REQUIRE(bench.Step());
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(0.5 + 2.0 * StepSeconds));
    REQUIRE(bench.Run(Command::StepBackward) && bench.Step());
    CHECK(bench.IsAt(0.5 + StepSeconds));

    REQUIRE(bench.Run(Command::ToEnd) && bench.Step());
    CHECK(bench.IsAt(1.0));
    REQUIRE(bench.Run(Command::StepForward) && bench.Step());
    CHECK(bench.IsAt(StepSeconds));
    REQUIRE(bench.Run(Command::ToStart) && bench.Step());
    CHECK(bench.IsAt(0.0) && !bench.Preview().IsPlaying());
    REQUIRE(bench.Run(Command::StepBackward) && bench.Step());
    CHECK(bench.IsAt(1.0 - StepSeconds));

    // 반복이 꺼져 있으면 끝을 넘지 않는다.
    REQUIRE(bench.Run(Command::Loop) && bench.Run(Command::ToEnd) &&
            bench.Run(Command::StepForward) && bench.Step());
    CHECK(bench.IsAt(1.0));
}

// 빠르기는 재생에만 쓰인다. 한 프레임의 길이는 같다.
TEST(EditorAnimation_BlendPreviewSpeedScalesTheTime) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    REQUIRE(bench.Run(AnimationPreviewSpeedCommand(AnimationPreviewSpeedChoice::Half)) &&
            bench.Step());
    CHECK(bench.IsAt(PlayFrame * 0.5));
    REQUIRE(bench.Preview().SetCustomSpeed(3.0) && bench.SeekTo(0.0) &&
            bench.Run(Command::PlayPause) && bench.Step());
    CHECK(bench.IsAt(PlayFrame * 3.0));
    CHECK(bench.Preview().SetCustomSpeed(0.0).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Preview().Speed().Custom() == 3.0);
    REQUIRE(bench.SeekTo(0.0) && bench.Run(Command::StepForward) && bench.Step());
    CHECK(bench.IsAt(StepSeconds));
}

// 멈춘 동안 바꾼 반복과 후처리도 캐릭터에 간다.
TEST(EditorAnimation_BlendPreviewSettingsReachAPausedCharacter) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Run(Command::PlayPause) && bench.Step());
    const auto isLooping = [](SkeletalMeshComponent& mesh) noexcept { return mesh.IsLooping(); };
    const auto hasPostProcess = [](SkeletalMeshComponent& mesh) noexcept {
        return mesh.IsPostProcessEnabled();
    };
    CHECK(bench.With(isLooping) && bench.With(hasPostProcess));
    REQUIRE(bench.Run(Command::Loop) && bench.Run(Command::PostProcess) && bench.Step());
    CHECK(!bench.With(isLooping) && !bench.With(hasPostProcess));
    REQUIRE(bench.Run(Command::Loop) && bench.Run(Command::PostProcess) && bench.Step());
    CHECK(bench.With(isLooping) && bench.With(hasPostProcess));
}

// 모두 한 장인 블렌드에는 옮길 시간이 없다. 재생과 반복은 켜 둔다.
TEST(EditorAnimation_BlendPreviewOfSingleFrames) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.isSingleFrame = true}) && bench.Step());
    CHECK(bench.Preview().Message() == AnimationBlendPreviewMessage::None);
    for (const Command command :
         {Command::StepForward, Command::StepBackward, Command::ToStart, Command::ToEnd}) {
        CHECK(!bench.IsEnabled(command));
    }

    const ui::Slider& bar = *bench.Preview().ScrubBar()->Bar();
    CHECK(!bar.IsEnabled() && bench.IsEnabled(Command::Loop));
    CHECK(ShowsAs(bench.Preview().PositionText(), "Single frame"));
    CHECK(!bench.Preview().PositionToolTip().IsEmpty());

    // 꺼진 막대는 눌러도 멈추지 않는다.
    REQUIRE(bench.screen.Click(CenterOf(bar)) && bench.Step());
    CHECK(bench.Preview().IsPlaying());
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step());
    CHECK(!bench.Preview().IsPlaying());
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step());
    CHECK(bench.Preview().IsPlaying());
}

TEST(EditorAnimation_BlendPreviewWithoutRealtime) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Step());
    bench.View().SetRealtime(false);
    REQUIRE(StepBy(bench, 2));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(PlayFrame));
    REQUIRE(bench.SeekTo(0.5));
    CHECK(bench.IsAt(0.5));
    bench.View().SetRealtime(true);
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step());
    CHECK(bench.IsAt(0.5 + PlayFrame));
}

// 멈춰 있어도 점의 완화는 이어진다.
TEST(EditorAnimation_BlendPreviewSmoothsWhilePaused) {
    constexpr int32 LongEnough = 128;
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.smoothingTime = 0.25f}) && bench.SeekTo(0.5) && bench.Step());
    const auto smoothed = [&bench]() noexcept {
        const Optional<Vec2d>& now = bench.Preview().SmoothedInput();
        return now ? now->x : -1.0;
    };
    CHECK(IsNear(smoothed(), 300.0));
    bench.Preview().SetInput(Vec2d{0.0, 0.0});
    REQUIRE(StepBy(bench, 2));
    CHECK(smoothed() > 1.0 && smoothed() < 299.0);
    CHECK(bench.Preview().Input()->x == 0.0 && IsNear(bench.Preview().Position(), 0.5));
    REQUIRE(StepBy(bench, LongEnough));
    CHECK(Near(smoothed(), 0.0, 1.0) && IsNear(bench.Preview().Position(), 0.5));
    CHECK(Near(bench.Arm(), ArmStart + ArmSpeed * 0.5 + LeftArmOffset, 0.5));
}

// Loop and Reset은 한 바퀴를 돈 프레임에 원점으로 돌아가고, Loop는 이어 간다.
TEST(EditorAnimation_BlendPreviewLoopsAndResetsRootMotion) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasRootMotion = true}));
    CHECK(bench.IsChecked(Command::RootMotionLoopAndReset));
    REQUIRE(StepBy(bench, 4));
    CHECK(IsNear(bench.Walked(), RootSpeed * 4.0 * PlayFrame));
    // 자리를 옮기면 원점에서 시작한다.
    REQUIRE(bench.SeekTo(1.0 - PlayFrame * 1.5));
    CHECK(IsNear(bench.Walked(), 0.0));
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step());
    CHECK(IsNear(bench.Walked(), RootSpeed * PlayFrame));
    REQUIRE(bench.Step());
    CHECK(IsNear(bench.Walked(), 0.0) && IsNear(bench.Preview().Position(), PlayFrame * 0.5));

    REQUIRE(bench.Run(Command::RootMotionLoop) && bench.SeekTo(1.0 - PlayFrame * 1.5) &&
            bench.Run(Command::PlayPause) && StepBy(bench, 2));
    CHECK(bench.IsChecked(Command::RootMotionLoop) &&
          !bench.IsChecked(Command::RootMotionLoopAndReset));
    CHECK(IsNear(bench.Walked(), RootSpeed * 2.0 * PlayFrame));

    REQUIRE(bench.Run(Command::RootMotionIgnore) && StepBy(bench, 2));
    CHECK(IsNear(bench.Walked(), 0.0));
}

// 편집으로 root motion이 없어지면 캐릭터가 원점으로 돌아가고 메뉴가 꺼진다. 고른 방식은 남는다.
TEST(EditorAnimation_BlendPreviewLosesRootMotion) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasRootMotion = true}) && StepBy(bench, 4));
    REQUIRE(bench.Walked() > 1.0 && bench.IsEnabled(Command::RootMotionLoop));
    REQUIRE(bench.LoadBlend());
    CHECK(IsNear(bench.Walked(), 0.0));
    for (const Command command :
         {Command::RootMotionIgnore, Command::RootMotionLoop, Command::RootMotionLoopAndReset}) {
        CHECK(!bench.IsEnabled(command));
        CHECK(bench.IsChecked(command) == (command == Command::RootMotionIgnore));
    }

    REQUIRE(bench.LoadBlend({.hasRootMotion = true}));
    CHECK(bench.IsEnabled(Command::RootMotionLoop) &&
          bench.IsChecked(Command::RootMotionLoopAndReset));
}

// 이벤트는 재생할 때만 보인다. 긁거나 한 프레임씩 가면 보이지 않는다.
TEST(EditorAnimation_BlendPreviewShowsEventsWhilePlaying) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasEvents = true}) && bench.SeekTo(0.2) && bench.SeekTo(0.6));
    // 구간 이벤트의 안이다.
    REQUIRE(bench.Step() && bench.Run(Command::StepBackward) && bench.Step());
    const AnimationPreviewEvents& events = bench.Preview().Panel()->Events();
    CHECK(events.IsEmpty() && !HasText(&bench.Viewport(), "step"));
    // step은 0.3초에 있다.
    REQUIRE(bench.SeekTo(0.29) && bench.Run(Command::PlayPause) && bench.Step());
    CHECK(!events.IsEmpty() && HasText(&bench.Viewport(), "step"));
}

// 막대를 누르면 멈추고 그 자리의 자세다. 끌면 따라간다.
TEST(EditorAnimation_BlendPreviewScrubBarMovesTheTime) {
    // 막대의 한 점이 1/수백 바퀴라 자리가 정확하지 않다.
    constexpr double Tolerance = 1.0e-2;
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Step());
    const ui::Slider& bar = *bench.Preview().ScrubBar()->Bar();
    const Vec2 size = bar.GetGeometry().size;
    const Vec2 end = ScreenAt(bar, size);
    REQUIRE(size.x > 50.0f && size.y > 0.0f);
    CHECK(end.x <= bench.screen.size.x && end.y <= bench.screen.size.y);
    CHECK(IsNear(bar.GetValue(), PlayFrame));

    REQUIRE(bench.screen.Down(BarAt(bar, 0.25)) && bench.Step());
    CHECK(!bench.Preview().IsPlaying());
    CHECK(Near(bench.Preview().Position(), 0.25, Tolerance));
    REQUIRE(bench.screen.MoveTo(BarAt(bar, 0.75)) && bench.Step());
    const double at = bench.Preview().Position();
    CHECK(Near(at, 0.75, Tolerance) && bench.IsPosedAt(at));
    // 막대 밖으로 끌면 끝이다.
    REQUIRE(bench.screen.MoveTo(BarAt(bar, 1.5)) && bench.Step());
    CHECK(bench.IsAt(1.0));
    REQUIRE(bench.screen.Up(BarAt(bar, 0.5)) && bench.Step());
    CHECK(Near(bench.Preview().Position(), 0.5, Tolerance) && !bench.Preview().IsPlaying());

    // 지금 자리를 그대로 눌러도 멈춘다.
    REQUIRE(bench.SeekTo(0.5) && bench.Run(Command::PlayPause));
    REQUIRE(bench.Preview().IsPlaying() && bench.screen.Click(BarAt(bar, 0.5)));
    CHECK(!bench.Preview().IsPlaying());
}

// 단축키는 격자 화면, viewport, 막대 가운데 어디를 누른 뒤에도 듣는다.
TEST(EditorAnimation_BlendPreviewShortcuts) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.screen.app.SetCommands({}, bench.content.commands));
    // 격자 화면의 왼쪽 위 구석에는 표본이 없다.
    constexpr Vec2 Corner{4, 4};
    REQUIRE(bench.screen.Click(ScreenAt(bench.GridView(), Corner)) && bench.Step(0.0));
    CHECK(KeysWork(bench));
    // 막대는 초점을 받지 않으므로 격자 화면에 남는다.
    const ui::Slider& bar = *bench.Preview().ScrubBar()->Bar();
    REQUIRE(bench.screen.Click(BarAt(bar, 0.5)) && bench.Step(0.0));
    CHECK(bench.screen.app.GetFocus(0).Get() != &bar && KeysWork(bench));

    REQUIRE(bench.screen.Click(CenterOf(bench.Viewport())) && bench.Step(0.0));
    CHECK(KeysWork(bench, true));
}

// viewport가 가려진 동안 옮긴 자리는 다시 보일 때 쓰인다.
TEST(EditorAnimation_BlendPreviewSeeksWhileHidden) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.25));
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.CloseTab(AnimationBlendViewportTab) && bench.Settle());
    bench.Preview().Seek(0.75);
    REQUIRE(bench.Step());
    CHECK(IsNear(bench.Preview().Position(), 0.75) && bench.IsPosedAt(0.25));
    CHECK(IsNear(bench.Preview().ScrubBar()->Bar()->GetValue(), 0.75));
    REQUIRE(docks.OpenTab(AnimationBlendViewportTab) && bench.Settle());
    CHECK(bench.IsAt(0.75));
}

} // namespace animation_blend_preview_play_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
