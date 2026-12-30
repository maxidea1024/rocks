#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewFloor.h"
#include "AnimationCompositionPreviewTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <Core/Text/String.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Time/TimeRuler.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>

#include <Base/InitializerList.h>

// 컴포지션 창의 미리 보기가 재생하는 것이다(Docs/Design/AnimationComposition 13.15.5–13.15.7절):
// 방향과 반복, 한 프레임, 섹션, 캐릭터의 자리, 보이는 줄, 눈금과 시간 칸, 단축키.
namespace animation_composition_preview_play_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_preview_test_support;

namespace {

using inspector_rows_test_support::HasText;
using Command = AnimationPreviewCommand;

// 타임라인은 30fps다.
constexpr double TimelineFrame = 1.0 / 30.0;
// 장면의 길이와 Loop 섹션의 시작(초)이다.
constexpr double Length = 2.5;
constexpr double LoopStart = 1.0;

bool StepBy(CompositionPreviewBench& bench, int32 frames) noexcept {
    for (int32 frame = 0; frame < frames; ++frame) {
        if (!bench.Step()) {
            return false;
        }
    }

    return true;
}

bool RunAndStep(CompositionPreviewBench& bench, Command command, double seconds = 0.0) noexcept {
    return bench.Run(command) && bench.Step(seconds);
}

Vec2 ScreenAt(const ui::Element& element, float x, float y) noexcept {
    const ui::Geometry& geometry = element.GetGeometry();
    return geometry.render.Apply({geometry.size.x * x, geometry.size.y * y});
}

// 눈금 줄에서 seconds의 창 좌표다.
Vec2 RulerAt(CompositionPreviewBench& bench, double seconds) noexcept {
    const Interval<double>& range = bench.Timeline().Scale().Range();
    constexpr float NearBottom = 0.8f;
    return ScreenAt(*bench.Timeline().Ruler(),
                    static_cast<float>((seconds - range.min) / (range.max - range.min)),
                    NearBottom);
}

// 키를 눌렀다 놓고 장면까지 간다. 시간은 보내지 않는다.
bool Press(CompositionPreviewBench& bench, input::Key key) noexcept {
    return bench.screen.Key(key) && bench.screen.Key(key, false) && bench.Step(0.0);
}

// 창의 재생 단축키가 모두 듣는지다. 끝나면 처음에 멈춰 있다.
bool KeysWork(CompositionPreviewBench& bench) noexcept {
    const bool wasPlaying = bench.Preview().IsPlaying();
    return Press(bench, input::Key::Space) && bench.Preview().IsPlaying() != wasPlaying &&
           Press(bench, input::Key::End) && bench.IsAt(Length) && !bench.Preview().IsPlaying() &&
           Press(bench, input::Key::Left) && bench.IsAt(Length - TimelineFrame) &&
           Press(bench, input::Key::Home) && bench.IsAt(0.0) && Press(bench, input::Key::Right) &&
           bench.IsAt(TimelineFrame) && Press(bench, input::Key::Home);
}

// root motion으로 seconds만큼 걸은 자리인지다. 바닥 밖이면 접힌다.
bool HasWalked(CompositionPreviewBench& bench, double seconds) noexcept {
    const double radius = bench.Shown().Scene()->FloorRadius();
    return IsNear(bench.Walked(), WrapOntoPreviewFloor(Vec2d(RootSpeed * seconds, 0.0), radius).x);
}

// 연결을 모두 끊는다. 사슬이 둘이 된다: Default, Loop.
bool ClearLinks(CompositionPreviewBench& bench) noexcept {
    return bench.Change("Clear", [](AnimationCompositionDraft& draft) noexcept {
        draft.ClearSectionLinks();
        return Result<void>::Success();
    }) && bench.LoadComposition();
}

} // namespace

TEST(EditorAnimation_CompositionPreviewPlaysBothWays) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(0.0));
    REQUIRE(StepBy(bench, 4));
    CHECK(bench.IsAt(4.0 * PlayFrame));

    REQUIRE(RunAndStep(bench, Command::PlayReverse, PlayFrame));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(3.0 * PlayFrame));
    REQUIRE(RunAndStep(bench, Command::PlayReverse, PlayFrame));
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(3.0 * PlayFrame));
    REQUIRE(RunAndStep(bench, Command::PlayPause, PlayFrame));
    CHECK(bench.IsAt(2.0 * PlayFrame));
    REQUIRE(RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(3.0 * PlayFrame));
}

// 눈금 위의 자리로 가고, 처음과 끝은 길의 것이다. 반복을 켜 둔 채 끝으로 가도 끝 자세다.
TEST(EditorAnimation_CompositionPreviewStepsAndJumps) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5));
    REQUIRE(RunAndStep(bench, Command::StepForward));
    CHECK(bench.IsAt(0.5 + TimelineFrame) && !bench.Preview().IsPlaying());
    REQUIRE(bench.Run(Command::StepBackward) && RunAndStep(bench, Command::StepBackward));
    CHECK(bench.IsAt(0.5 - TimelineFrame));

    REQUIRE(bench.Preview().IsLooping() && RunAndStep(bench, Command::ToEnd));
    CHECK(bench.IsAt(Length) && bench.PlayedSection() == 1);
    // 멈춘 동안에는 끝에 머문다.
    REQUIRE(StepBy(bench, 3));
    CHECK(bench.IsAt(Length));
    // Loop는 자기로 돌아간다.
    REQUIRE(RunAndStep(bench, Command::StepForward));
    CHECK(bench.IsAt(LoopStart));
    REQUIRE(RunAndStep(bench, Command::ToStart));
    CHECK(bench.IsAt(0.0) && bench.PlayedSection() == 0);
}

// 스스로 도는 섹션은 반복을 꺼도 돈다. 연결이 없으면 끝에서 멈추고, 다시 누르면 처음부터다.
TEST(EditorAnimation_CompositionPreviewLoops) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Run(Command::Loop) && !bench.Preview().IsLooping());
    REQUIRE(bench.SeekTo(Length - PlayFrame * 0.5) &&
            RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(LoopStart + PlayFrame * 0.5));

    REQUIRE(ClearLinks(bench) && bench.SeekTo(LoopStart - PlayFrame * 0.5));
    CHECK(bench.PlayedSection() == 0);
    REQUIRE(RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(!bench.Preview().IsPlaying() && bench.PlayedSection() == 0);
    CHECK(IsNear(*bench.Preview().Time(), LoopStart));
    REQUIRE(RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(PlayFrame));

    // 역재생은 이 사슬의 처음에서 멈춘다.
    REQUIRE(bench.SeekTo(PlayFrame * 0.5) && RunAndStep(bench, Command::PlayReverse, PlayFrame));
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(0.0));

    // 반복을 켜면 사슬의 처음으로 돌아가고, 다른 사슬로 넘어가지 않는다.
    REQUIRE(bench.Run(Command::Loop) && bench.SeekTo(LoopStart - PlayFrame * 0.5) &&
            RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(PlayFrame * 0.5));
}

// 섹션으로 가면 재생 상태가 남고, 거꾸로 가는 중이면 섹션의 끝이다.
TEST(EditorAnimation_CompositionPreviewGoesToSections) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    AnimationCompositionPreview& preview = bench.Preview();
    const uint32 loop = bench.Edits().SectionNumber(1);
    preview.GoToSection(loop);
    REQUIRE(bench.Step());
    CHECK(preview.IsPlaying() && bench.IsAt(LoopStart + PlayFrame));
    preview.SetPlaying(false);
    preview.GoToSection(loop);
    REQUIRE(bench.Step());
    CHECK(!preview.IsPlaying() && bench.IsAt(LoopStart));
    REQUIRE(bench.Run(Command::PlayReverse));
    preview.GoToSection(loop);
    REQUIRE(bench.Step());
    CHECK(preview.IsPlaying() && bench.IsAt(Length - PlayFrame));

    // Preview All은 놓인 순서로 모두 보고 처음으로 돌아간다.
    REQUIRE(bench.Run(Command::PlayForward));
    preview.PreviewAll();
    REQUIRE(bench.SeekTo(Length - PlayFrame * 0.5) &&
            RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(preview.State().IsPreviewingAll() && bench.IsAt(PlayFrame * 0.5));
}

TEST(EditorAnimation_CompositionPreviewSpeedScalesTheTime) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Preview().SetCustomSpeed(3.0) && bench.Step());
    CHECK(bench.IsAt(PlayFrame * 3.0));
    CHECK(bench.Preview().SetCustomSpeed(0.0).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Preview().Speed().Custom() == 3.0);
    REQUIRE(bench.SeekTo(0.0) && RunAndStep(bench, Command::StepForward));
    CHECK(bench.IsAt(TimelineFrame));
}

TEST(EditorAnimation_CompositionPreviewWithoutRealtime) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Step());
    bench.View().SetRealtime(false);
    REQUIRE(StepBy(bench, 2));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(PlayFrame));
    REQUIRE(bench.SeekTo(0.5));
    CHECK(bench.IsAt(0.5));
}

// 에셋의 배율이 0이면 재생할 수 없고 까닭을 보인다. 옮길 수는 있다.
TEST(EditorAnimation_CompositionPreviewOfAStillComposition) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.rateScale = 0.0f}) && bench.Step());
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(0.0));
    for (const Command command : {Command::PlayPause, Command::PlayForward, Command::PlayReverse}) {
        CHECK(!bench.IsEnabled(command));
        const Text reason =
            bench.content.commands->Describe(CompositionPreviewBench::CommandId(command));
        CHECK(
            ShowsAs(reason, "The Rate Scale of this composition is 0, so its time does not move"));
    }

    REQUIRE(bench.IsEnabled(Command::ToEnd) && bench.SeekTo(1.5));
    CHECK(bench.IsAt(1.5));
    // 고치면 켜진다.
    REQUIRE(bench.LoadComposition());
    CHECK(bench.IsEnabled(Command::PlayPause) && bench.Preview().WhyStill().IsEmpty());
}

// 배율이 음수면 재생 단추가 시간을 거꾸로 돌린다. 끝은 시간이 가는 쪽이다.
TEST(EditorAnimation_CompositionPreviewOfANegativeRate) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.rateScale = -1.0f}) && bench.SeekTo(0.5));
    REQUIRE(RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(0.5 - PlayFrame));
    REQUIRE(RunAndStep(bench, Command::PlayReverse, PlayFrame));
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(0.5));
}

// Loop and Reset의 자리는 재생한 길로만 정해진다. 긁은 것과 재생한 것이 같고, 섹션이 돌면 그 섹션에
// 처음 들어갈 때의 자리로 간다.
TEST(EditorAnimation_CompositionPreviewPlacesTheCharacter) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasRootMotion = true}));
    CHECK(bench.Preview().HasRootMotion());
    REQUIRE(StepBy(bench, 4));
    CHECK(HasWalked(bench, 4.0 * PlayFrame));
    REQUIRE(bench.SeekTo(1.5));
    CHECK(HasWalked(bench, 1.5));
    REQUIRE(bench.SeekTo(Length - PlayFrame * 0.5) &&
            RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.IsAt(LoopStart + PlayFrame * 0.5) && HasWalked(bench, LoopStart + PlayFrame * 0.5));
    REQUIRE(RunAndStep(bench, Command::PlayReverse, PlayFrame));
    CHECK(HasWalked(bench, *bench.Preview().Time()));

    REQUIRE(RunAndStep(bench, Command::RootMotionIgnore));
    CHECK(IsNear(bench.Walked(), 0.0));
}

// Loop는 이어서 걷는다. 옮기면 그 자리까지 걸은 곳에서 시작한다.
TEST(EditorAnimation_CompositionPreviewLoopKeepsWalking) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasRootMotion = true}) && bench.Run(Command::RootMotionLoop));
    REQUIRE(bench.SeekTo(Length - PlayFrame * 0.5));
    CHECK(HasWalked(bench, Length - PlayFrame * 0.5));
    REQUIRE(RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.IsAt(LoopStart + PlayFrame * 0.5) && HasWalked(bench, Length + PlayFrame * 0.5));
}

// 보이는 줄을 바꿔도 재생은 이어지고, 움직임은 첫 줄에서 나온다. 없는 줄이면 첫 줄이다.
TEST(EditorAnimation_CompositionPreviewShowsATrack) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasRootMotion = true}) && StepBy(bench, 4));
    AnimationCompositionPreview& preview = bench.Preview();
    const uint32 base = bench.Edits().TrackNumber(0);
    const uint32 upper = bench.Edits().TrackNumber(1);
    CHECK(preview.ShownTrack() == base);
    preview.ShowTrack(upper);
    REQUIRE(bench.Step());
    CHECK(preview.ShownTrack() == upper && preview.IsPlaying());
    CHECK(bench.IsPosedAt(5.0 * PlayFrame, 1) && HasWalked(bench, 5.0 * PlayFrame));

    REQUIRE(bench.Change("Remove Track", [](AnimationCompositionDraft& draft) noexcept {
        return draft.RemoveTrack(1);
    }));
    CHECK(preview.ShownTrack() == base);
    REQUIRE(bench.LoadComposition({.hasRootMotion = true}));
    CHECK(bench.IsPosedAt(*preview.Time()));
}

// 이벤트는 재생할 때만 보인다. 건너뛴 자리의 것은 나지 않는다.
TEST(EditorAnimation_CompositionPreviewShowsEventsWhilePlaying) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasEvents = true}) && bench.SeekTo(0.2) && bench.SeekTo(0.4));
    REQUIRE(RunAndStep(bench, Command::StepBackward));
    const AnimationPreviewEvents& events = bench.Preview().Panel()->Events();
    CHECK(events.IsEmpty() && !bench.Viewport().IsNoticeShown());
    // step은 0.3초에 있다. 두 줄의 클립이 함께 낸다.
    REQUIRE(bench.SeekTo(0.29) && RunAndStep(bench, Command::PlayPause, PlayFrame));
    CHECK(!events.IsEmpty() && HasText(&bench.Viewport(), "step x2"));

    // 끄면 떠 있던 것도 바로 사라지고 새로 나지 않는다. 켜면 다시 보인다.
    CHECK(bench.content.commands->IsChecked(CompositionPreviewBench::CommandId(Command::Events)));
    REQUIRE(RunAndStep(bench, Command::Events, PlayFrame));
    CHECK(events.IsEmpty() && !bench.Viewport().IsNoticeShown());
    REQUIRE(bench.SeekTo(0.29) && RunAndStep(bench, Command::PlayPause, PlayFrame));
    CHECK(events.IsEmpty());
    REQUIRE(bench.Run(Command::Events) && bench.SeekTo(0.29) &&
            RunAndStep(bench, Command::PlayPause, PlayFrame));
    CHECK(!events.IsEmpty() && HasText(&bench.Viewport(), "step x2"));
}

// 눈금을 긁으면 멈추고 따라온다. 가운데 단추는 자세를 그대로 두고 눈금만 옮긴다.
TEST(EditorAnimation_CompositionPreviewRulerMovesTheTime) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Step());
    REQUIRE(bench.screen.Down(RulerAt(bench, 0.5)) && bench.screen.MoveTo(RulerAt(bench, 1.5)) &&
            bench.Timeline().IsScrubbing() && bench.Step());
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(bench.Timeline().CurrentTime()));
    CHECK(Near(bench.Timeline().CurrentTime(), 1.5, TimelineFrame));
    REQUIRE(bench.screen.Up(RulerAt(bench, 1.5)) && bench.Step());
    const double shown = bench.Timeline().CurrentTime();
    CHECK(bench.IsAt(shown));

    constexpr input::MouseButton Middle = input::MouseButton::Middle;
    const Vec2 target = RulerAt(bench, 0.75);
    REQUIRE(bench.screen.Send(ui::PointerEventType::Down, RulerAt(bench, 0.5), Middle) &&
            bench.screen.Send(ui::PointerEventType::Move, target, Middle) &&
            bench.screen.Send(ui::PointerEventType::Up, target, Middle) && StepBy(bench, 2));
    CHECK(Near(bench.Timeline().CurrentTime(), 0.75, TimelineFrame));
    CHECK(IsNear(*bench.Preview().Time(), shown) && bench.IsPosedAt(shown));
    // 다시 재생하면 재생의 시간으로 돌아온다.
    REQUIRE(RunAndStep(bench, Command::PlayForward, PlayFrame));
    CHECK(bench.IsAt(*bench.Preview().Time()));
}

// 시간 칸은 고친 때만 옮긴다. 재생하는 동안 들어갔다 나오면 그대로 간다.
TEST(EditorAnimation_CompositionPreviewTimeBox) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && StepBy(bench, 4));
    ui::SpinBox& box = *bench.Timeline().TimeBox();
    REQUIRE(bench.screen.Click(ScreenAt(box, 0.5f, 0.5f)) && box.IsEditing() && StepBy(bench, 4));
    REQUIRE(bench.screen.app.SetFocus(0, bench.Timeline().Lanes()) && bench.Step());
    CHECK(bench.Preview().IsPlaying() && bench.IsAt(9.0 * PlayFrame));

    REQUIRE(bench.screen.Click(ScreenAt(box, 0.5f, 0.5f)) && box.IsEditing());
    REQUIRE(bench.screen.Key(input::Key::LeftControl) && bench.screen.Key(input::Key::A) &&
            bench.screen.Key(input::Key::A, false) &&
            bench.screen.Key(input::Key::LeftControl, false));
    REQUIRE(bench.screen.app.RouteKey(0, input::InputEvent::Text('4')) &&
            bench.screen.app.RouteKey(0, input::InputEvent::Text('5')));
    REQUIRE(Press(bench, input::Key::Enter));
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(1.5));
}

// 단축키는 줄, 눈금 줄 가운데 어디를 누른 뒤에도 듣는다.
TEST(EditorAnimation_CompositionPreviewShortcuts) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.screen.app.SetCommands({}, bench.content.commands));
    REQUIRE(bench.screen.app.SetFocus(0, bench.Timeline().Lanes()));
    CHECK(KeysWork(bench));
    REQUIRE(bench.screen.Click(RulerAt(bench, 0.5)) && bench.Step(0.0));
    CHECK(KeysWork(bench));
}

// viewport가 가려진 동안 옮긴 자리는 다시 보일 때 쓰인다.
TEST(EditorAnimation_CompositionPreviewSeeksWhileHidden) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.25));
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.CloseTab(AnimationCompositionViewportTab) && bench.Settle());
    bench.Preview().SeekTime(0.75);
    REQUIRE(bench.Step());
    CHECK(IsNear(*bench.Preview().Time(), 0.75) && bench.IsPosedAt(0.25));
    REQUIRE(docks.OpenTab(AnimationCompositionViewportTab) && bench.Settle());
    CHECK(bench.IsAt(0.75));
}

} // namespace animation_composition_preview_play_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
