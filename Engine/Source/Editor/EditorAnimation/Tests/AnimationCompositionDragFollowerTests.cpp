#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Timeline/AnimationTimelineReveal.h"
#include "../Private/Timeline/AnimationTimelineRowStack.h"
#include "AnimationCompositionPreviewTestBench.h"

#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Application/Application.h>

// 이벤트를 끄는 동안 Shift로 미리 보기를 따라오게 하는 것이다(Docs/Design/AnimationComposition
// 13.16.7절). 창에서 본다.
namespace animation_composition_drag_follower_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_preview_test_support;

namespace {

constexpr StringView Hint = "Hold Shift to preview the position";
// 이벤트 Hit의 시간이다.
constexpr double HitTime = 1.5;
// 끌어서 가는 거리(초)다. 세그먼트와 섹션의 경계에서 멀다.
constexpr double FarLeft = -1.0;

struct FollowBench : CompositionPreviewBench {
    // 재생하는 창이다. seconds로 가서 멈춘다.
    bool OpenAt(double seconds) noexcept {
        if (!OpenPlaying() || !SeekTo(seconds)) {
            return false;
        }

        // 줄의 자리는 위에 어떤 줄이 있는지에 따라 달라진다.
        const Optional<usize> lane = FindAnimationTimelineRow(
            window->Rows(),
            ToTrackItemId(AnimationTimelineItemKind::EventTrack, Edits().EventTrackNumber(0)));
        if (!lane) {
            return false;
        }

        Timeline().RevealLane(*lane);
        return Step(0.0);
    }

    ui::TrackItemId Hit() noexcept {
        (void)Edits().Revision();
        return ToTrackItemId(AnimationTimelineItemKind::Event, Edits().EventNumber(0));
    }

    // Hit의 이름 상자의 가운데에서 seconds만큼 떨어진 창 좌표다.
    Vec2 HitAt(double offset) noexcept {
        const ui::TrackLaneView& lanes = Timeline().Lanes();
        const auto box = lanes.NameBox(Hit());
        CHECK(box);
        const Vec2 center = box ? (box->min + box->max) * 0.5f : Vec2();
        return lanes.GetGeometry().render.Apply(center) + WidthOf(offset);
    }

    // seconds가 화면에서 차지하는 폭이다.
    Vec2 WidthOf(double seconds) noexcept {
        const Interval<double>& range = Timeline().Scale().Range();
        const float width = Timeline().Lanes().GetGeometry().size.x;
        return Vec2(static_cast<float>(seconds / (range.max - range.min)) * width, 0.0f);
    }

    // 눌러서 offset초만큼 끈다. 놓지 않는다. 두 번 옮겨야 끌기가 시작된 뒤의 자리로 간다.
    bool Drag(double offset) noexcept {
        grabbed = HitAt(0.0);
        reach = HitAt(offset);
        return screen.Down(grabbed) && screen.MoveTo((grabbed + reach) * 0.5f) &&
               screen.MoveTo(reach) && Timeline().Lanes().IsDragging() && Step(0.0);
    }

    // 끌던 것을 조금 더 옮긴다.
    bool Nudge() noexcept {
        reach = reach + WidthOf(NudgeSeconds);
        return screen.MoveTo(reach) && Step(0.0);
    }

    // 끄는 동안 화면에 보이는 Hit의 시간이다.
    double ShownHit() noexcept {
        (void)Edits().Revision();
        return static_cast<double>(Edits().TimeDraft().Events().Events()[0].time);
    }

    double StoredHit() noexcept {
        (void)Edits().Revision();
        return static_cast<double>(Edits().Stored().Events().Events()[0].time);
    }

    bool ShowsHint() const noexcept {
        return ShowsAs(Shell().status, Hint);
    }

    const RecordingWindow& Shell() const noexcept {
        return EditorShellBench::window;
    }

    static constexpr double NudgeSeconds = 0.1;
    Vec2 grabbed{};
    Vec2 reach{};
};

} // namespace

// Shift를 누르면 이벤트의 시간으로 가고, 떼면 그 자리에 남는다. 놓으면 재생은 멈춰 있다.
TEST(EditorAnimation_CompositionFollowsTheDraggedEvent) {
    FollowBench bench;
    REQUIRE(bench.OpenAt(0.25) && !bench.ShowsHint() && bench.Drag(FarLeft));
    CHECK(bench.ShowsHint() && IsNear(*bench.Preview().Time(), 0.25));
    REQUIRE(bench.screen.Key(input::Key::LeftShift) && bench.Nudge());
    const double followed = bench.ShownHit();
    CHECK(followed < HitTime && IsNear(*bench.Preview().Time(), followed));
    CHECK(IsNear(bench.Timeline().CurrentTime(), followed));

    // 뗀 동안에는 이벤트만 간다. 다시 누르면 따라온다.
    REQUIRE(bench.screen.Key(input::Key::LeftShift, false) && bench.Nudge());
    CHECK(bench.ShownHit() > followed && IsNear(*bench.Preview().Time(), followed));
    REQUIRE(bench.screen.Key(input::Key::LeftShift) && bench.Nudge());
    CHECK(IsNear(*bench.Preview().Time(), bench.ShownHit()));

    REQUIRE(bench.screen.Up(bench.reach) && bench.screen.Key(input::Key::LeftShift, false) &&
            bench.Settle());
    CHECK(!bench.ShowsHint() && bench.Shell().status.IsEmpty());
    CHECK(bench.StoredHit() < HitTime && !bench.Preview().IsPlaying());
    CHECK(IsNear(*bench.Preview().Time(), bench.StoredHit()));
}

// 취소하면 끌기 전의 시간과 재생으로 돌아간다. 따라가지 않았으면 재생을 건드리지 않는다.
TEST(EditorAnimation_CompositionFollowRestoresWhenCanceled) {
    FollowBench bench;
    REQUIRE(bench.OpenAt(0.25));
    bench.Preview().SetPlaying(true);
    REQUIRE(bench.Step(0.0) && bench.Drag(FarLeft));
    CHECK(bench.Preview().IsPlaying());
    REQUIRE(bench.screen.Key(input::Key::LeftShift) && bench.Nudge());
    CHECK(!bench.Preview().IsPlaying() && *bench.Preview().Time() > 0.5);
    REQUIRE(bench.screen.Send(ui::PointerEventType::Cancel, bench.reach) && bench.Step(0.0));
    CHECK(!bench.Timeline().Lanes().IsDragging() && !bench.ShowsHint());
    CHECK(bench.Preview().IsPlaying() && IsNear(*bench.Preview().Time(), 0.25));
    CHECK(IsNear(bench.StoredHit(), HitTime));
    REQUIRE(bench.screen.Key(input::Key::LeftShift, false));

    REQUIRE(bench.Drag(FarLeft));
    REQUIRE(bench.screen.Send(ui::PointerEventType::Cancel, bench.reach) && bench.Step());
    CHECK(bench.Preview().IsPlaying() && IsNear(*bench.Preview().Time(), 0.25 + PlayFrame));
}

// 제자리에 놓은 것은 취소가 아니다. 따라간 자리에 남는다.
TEST(EditorAnimation_CompositionFollowStaysWhenDroppedInPlace) {
    FollowBench bench;
    REQUIRE(bench.OpenAt(0.25) && bench.Drag(FarLeft));
    REQUIRE(bench.screen.Key(input::Key::LeftShift) && bench.Nudge());
    REQUIRE(bench.screen.MoveTo(bench.grabbed) && bench.screen.Up(bench.grabbed) && bench.Settle());
    REQUIRE(bench.screen.Key(input::Key::LeftShift, false));
    CHECK(IsNear(bench.StoredHit(), HitTime) && IsNear(*bench.Preview().Time(), HitTime));
    CHECK(!bench.ShowsHint());
}

// 처음부터 누르고 있던 Shift는 선택에 더하기다. 한 번 떼었다 눌러야 따라간다.
TEST(EditorAnimation_CompositionFollowIgnoresTheFirstShift) {
    FollowBench bench;
    REQUIRE(bench.OpenAt(0.25) && bench.screen.Key(input::Key::LeftShift) && bench.Drag(FarLeft));
    CHECK(IsNear(*bench.Preview().Time(), 0.25));
    REQUIRE(bench.screen.Key(input::Key::LeftShift, false) && bench.Nudge());
    REQUIRE(bench.screen.Key(input::Key::LeftShift) && bench.Nudge());
    CHECK(IsNear(*bench.Preview().Time(), bench.ShownHit()));
    REQUIRE(bench.screen.Up(bench.reach) && bench.screen.Key(input::Key::LeftShift, false));
}

// 끄는 중에 창을 닫아도 상태 글이 남지 않는다.
TEST(EditorAnimation_CompositionFollowEndsWithTheWindow) {
    FollowBench bench;
    REQUIRE(bench.OpenAt(0.25) && bench.Drag(FarLeft) && bench.ShowsHint());
    bench.CloseContent();
    CHECK(bench.Shell().status.IsEmpty() && bench.Shell().statusChanges == 2);
}

} // namespace animation_composition_drag_follower_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
