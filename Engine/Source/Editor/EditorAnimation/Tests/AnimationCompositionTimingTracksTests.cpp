#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionCurveEditing.h"
#include "../Private/Composition/AnimationCompositionEventEditing.h"
#include "../Private/Composition/AnimationCompositionRows.h"
#include "../Private/Composition/AnimationCompositionTimingNumbers.h"
#include "../Private/Composition/AnimationCompositionTimingTracks.h"
#include "../Private/Composition/AnimationCompositionTracks.h"
#include "../Private/Curves/AnimationCurveTracks.h"
#include "../Private/Events/AnimationEventTracks.h"
#include "../Private/Timeline/AnimationTimelineReveal.h"
#include "../Private/Timeline/AnimationTimelineRowStack.h"
#include "AnimationCompositionEditsTestBench.h"

#include <Animation/AnimationClip.generated.h>
#include <Core/Math/Interval.h>
#include <TestSupport/NFailAllocator.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 타이밍 번호와 Timing 줄의 시험이다(Docs/Design/AnimationComposition 13.16.10절). 순서의 규칙은
// AnimationRuntime의 시험(CompositionTimingTests)이 본다.
namespace rocks::editor::animation_composition_timing_tracks_tests {

using namespace animation_composition_edits_test_support;

using Kind = AnimationTimelineItemKind;
using State = AnimationCompositionTimingState;
using ui::TrackItem;

// 줄의 번호다: 머리, DefaultSlot, UpperBody, Timing, Events 머리, Combat, Curves 머리.
constexpr usize TimingRow = 3;
constexpr usize RowCount = 7;

// CompositionBench에 구간 이벤트 Guard(0.25–0.75초)와 즉시 이벤트 Jump(1.75초)를, 클립 Walk에
// 이벤트 Step(0.5초)을 더한 것이다. 일어나는 차례는 이렇다.
//   1 Default, 2 Guard의 시작, 3 Step, 4 Guard의 끝, 5 Loop, 6 Hit, 7 Jump
struct TimingBench : CompositionBench {
    TimingBench() noexcept
        : tracks(edits), eventEditing(edits), eventTracks(eventEditing), curveEditing(edits),
          curveTracks(curveEditing), numbers(edits), timing(edits, numbers), rows(env.allocator) {
        ready =
            ready && AddEvents() &&
            ConnectAnimationCompositionRows(rows, edits, tracks, eventTracks, curveTracks, &timing);
        (void)rows.Revision();
    }

    bool AddEvents() noexcept {
        return Modify([&](AnimationComposition& target) noexcept {
                   ClipEvent guard;
                   guard.name = N("Guard");
                   guard.time = 0.25f;
                   guard.duration = 0.5f;
                   ClipEvent jump;
                   jump.name = N("Jump");
                   jump.time = 1.75f;
                   jump.immediate = true;
                   return target.events.TryPushBack(Move(guard)) &&
                          target.events.TryPushBack(Move(jump));
               }) &&
               Change<AnimationClip>(Asset(WalkId), [&](AnimationClip& clip) noexcept {
                   ClipEvent step;
                   step.name = N("Step");
                   step.time = 0.5f;
                   return clip.events.TryPushBack(Move(step)).IsOk();
               });
    }

    Optional<uint32> NumberOf(StringView event) noexcept {
        const Span<const ClipEvent> events = edits.Draft().Events().Events();
        for (uint32 index = 0; index < events.Size(); ++index) {
            if (events[index].name == N(event)) {
                return numbers.FindEvent(edits.EventNumber(index));
            }
        }

        return {};
    }

    // Timing 줄의 항목이다.
    Array<TrackItem> Items(double from = 0.0, double to = 9.0) noexcept {
        Array<TrackItem> items(env.allocator);
        (void)timing.Revision();
        CHECK(timing.ReadItems(0, Interval<double>(from, to), items));
        return items;
    }

    AnimationCompositionTracks tracks;
    AnimationCompositionEventEditing eventEditing;
    AnimationEventTracks eventTracks;
    AnimationCompositionCurveEditing curveEditing;
    AnimationCurveTracks curveTracks;
    AnimationCompositionTimingNumbers numbers;
    AnimationCompositionTimingTracks timing;
    AnimationTimelineRowStack rows;
};

// 에셋의 이벤트는 시간 순서가 아니어도 자기 번호를 찾는다.
TEST(EditorAnimation_CompositionTimingNumbersEvents) {
    TimingBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTimingNumbers& numbers = bench.numbers;
    REQUIRE(numbers.State() == State::Ready && numbers.Timings().Size() == 7);
    CHECK(numbers.FindSection(bench.edits.SectionNumber(0)) == Optional<uint32>(1u));
    CHECK(numbers.FindSection(bench.edits.SectionNumber(1)) == Optional<uint32>(5u));
    // 구간이면 시작의 번호다.
    CHECK(bench.NumberOf("Guard") == Optional<uint32>(2u));
    CHECK(bench.NumberOf("Hit") == Optional<uint32>(6u));
    CHECK(bench.NumberOf("Jump") == Optional<uint32>(7u));
    CHECK(!numbers.FindEvent(AnimationCompositionDraft::NoId).HasValue());

    const AnimationCompositionTiming& step = numbers.Timings()[2];
    REQUIRE(numbers.EventOf(step) != nullptr);
    CHECK(numbers.EventOf(step)->name == bench.N("Step"));
    CHECK(numbers.ClipOf(step) == bench.edits.SegmentClip(0, 0));
    CHECK(numbers.SlotOf(step) == bench.N("DefaultSlot"));
    const AnimationCompositionTiming& section = numbers.Timings()[0];
    CHECK(numbers.EventOf(section) == nullptr && numbers.ClipOf(section).IsNull());
    CHECK(numbers.SectionNameOf(section) == bench.N("Default"));
}

// 바뀐 것이 없으면 다시 구하지 않는다. 클립의 이벤트가 바뀌면 다시 구한다.
TEST(EditorAnimation_CompositionTimingFollowsTheClip) {
    TimingBench bench;
    REQUIRE(bench.ready);
    const uint64 revision = bench.numbers.Revision();
    CHECK(bench.numbers.Revision() == revision);
    REQUIRE(bench.Change<AnimationClip>(bench.Asset(WalkId), [](AnimationClip& clip) noexcept {
        clip.events[0].time = 0.1f;
        return true;
    }));
    CHECK(bench.numbers.Revision() != revision);
    CHECK(bench.NumberOf("Guard") == Optional<uint32>(3u));
}

// 끄는 동안에는 앞의 번호를 두고, 놓으면 다시 구한다.
TEST(EditorAnimation_CompositionTimingWaitsForTheDrag) {
    TimingBench bench;
    REQUIRE(bench.ready);
    const uint64 revision = bench.numbers.Revision();
    REQUIRE(bench.edits.BeginEdit());
    // Hit를 Jump의 뒤로 옮긴다.
    REQUIRE(
        bench.edits.Preview("Move Event", AnimationCompositionDraftEdit::CreateLambda(
                                              [&bench](AnimationCompositionDraft& draft) noexcept {
                                                  ClipEvent moved;
                                                  moved.name = bench.N("Hit");
                                                  moved.time = 1.9f;
                                                  return draft.Events().SetEvent(0, moved);
                                              })));
    CHECK(bench.numbers.Revision() == revision);
    CHECK(bench.NumberOf("Hit") == Optional<uint32>(6u));
    bench.edits.EndEdit(true);
    CHECK(bench.numbers.Revision() != revision);
    CHECK(bench.NumberOf("Hit") == Optional<uint32>(7u));
    CHECK(bench.NumberOf("Jump") == Optional<uint32>(6u));
}

// 구할 수 없으면 일부만 센 번호를 보이지 않고 줄에 까닭이 있다.
TEST(EditorAnimation_CompositionTimingTellsWhy) {
    TimingBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.timing.RowAt(0).iconToolTip.IsEmpty());
    const auto setLoops = [&](uint32 loops) noexcept {
        const bool done = bench.Modify([loops](AnimationComposition& target) noexcept {
            target.slotTracks[0].segments[0].loopCount = loops;
            return true;
        });
        (void)bench.rows.Revision();
        return done;
    };
    // 0번 반복은 놓을 수 없다.
    REQUIRE(setLoops(0));
    CHECK(bench.numbers.State() == State::NotReady && bench.numbers.Timings().IsEmpty());
    CHECK(bench.Items().IsEmpty() && !bench.NumberOf("Hit").HasValue());
    CHECK(bench.timing.RowAt(0).icon == ui::icons::Warning);
    CHECK(ShowsAs(bench.timing.RowAt(0).iconToolTip,
                  "The timing cannot be shown until the segments, sections, and events with "
                  "issues are fixed."));

    REQUIRE(setLoops(5000));
    CHECK(bench.numbers.State() == State::TooMany && bench.numbers.Timings().IsEmpty());
    CHECK(ShowsAs(bench.timing.RowAt(0).iconToolTip,
                  "There are too many events to show their timing."));

    REQUIRE(setLoops(1));
    CHECK(bench.numbers.State() == State::Ready && bench.numbers.Timings().Size() == 7);
    CHECK(bench.timing.RowAt(0).iconToolTip.IsEmpty());
}

// 메모리가 모자라 구하지 못한 번호는 에셋이 그대로여도 다음에 다시 구한다.
TEST(EditorAnimation_CompositionTimingRetriesAfterAFailure) {
    TimingBench bench;
    REQUIRE(bench.ready);
    rocks::test::NFailAllocator failing(bench.env.allocator);
    AnimationCompositionEdits edits(failing);
    REQUIRE(bench.StartEdits(edits));
    (void)edits.Revision();
    AnimationCompositionTimingNumbers numbers(edits);
    failing.FailFromAttempt(1);
    const uint64 failed = numbers.Revision();
    CHECK(numbers.State() == State::Failed && numbers.Timings().IsEmpty());
    // 거듭 실패하는 동안에는 화면을 다시 짓지 않는다.
    CHECK(numbers.Revision() == failed);
    failing.DisableFailure();
    CHECK(numbers.Revision() != failed && numbers.State() == State::Ready);
    CHECK(numbers.Timings().Size() == 7);
    edits.Release();
}

// 슬롯 줄과 이벤트 줄 사이의 한 줄이다. 번호는 고를 수 없는 표시다.
TEST(EditorAnimation_CompositionTimingRow) {
    TimingBench bench;
    REQUIRE(bench.ready && bench.rows.LaneCount() == RowCount);
    const AnimationTimelineRow row = bench.rows.RowAt(TimingRow);
    CHECK(ShowsAs(row.name, "Timing") && row.id == ui::TrackItemId::None && !row.canRename);
    CHECK(!row.hasChildren && row.menuLabel.IsEmpty() && !row.toolTip.IsEmpty());
    const ui::TrackLane lane = bench.rows.LaneAt(TimingRow);
    CHECK(lane.hasMarkers && lane.joinsMarkers && !lane.readOnly);

    const Array<TrackItem> items = bench.Items();
    REQUIRE(items.Size() == 7);
    CHECK(ShowsAs(items[0].name, "1") && ShowsAs(items[6].name, "7"));
    CHECK(items[2].kind == ui::TrackItemKind::Marker && items[2].start == 0.5);
    const auto isColor = [&](usize index, ui::ThemeSlot slot) noexcept {
        return items[index].color == ui::ColorRef::FromTheme(slot);
    };
    CHECK(isColor(0, ui::ThemeSlot::AccentBlue) && isColor(1, ui::ThemeSlot::AccentPurple));
    CHECK(isColor(2, ui::ThemeSlot::AccentPurple) && isColor(3, ui::ThemeSlot::AccentPink));
    CHECK(isColor(6, ui::ThemeSlot::AccentOrange));
    CHECK(ShowsAs(items[0].toolTip, "1. Section 'Default': 0.00s (frame 0)"));
    CHECK(
        ShowsAs(items[2].toolTip, "3. Event 'Step': 0.50s (frame 15), in Walk (slot DefaultSlot)"));
    // 보이는 범위의 것만 준다.
    CHECK(bench.Items(1.2, 1.6).Size() == 1);

    TrackItem found;
    CHECK(bench.rows.FindItem(items[2].id, found).Error() == ErrorCode::NotFound);
    CHECK(bench.timing.MoveItems({}, ui::EditChange::Final).Error() == ErrorCode::Unsupported);
    CHECK(bench.timing.RemoveItems({}).Error() == ErrorCode::Unsupported);
}

// 숨긴 종류가 있어도 번호는 그대로다.
TEST(EditorAnimation_CompositionTimingOptions) {
    TimingBench bench;
    REQUIRE(bench.ready);
    const auto shows = [&](const AnimationTimingOptions& options, StringView expected) noexcept {
        const uint64 revision = bench.timing.Revision();
        bench.timing.SetOptions(options);
        const Array<TrackItem> items = bench.Items();
        StringBuilder<> names(bench.env.allocator);
        for (const TrackItem& item : items) {
            auto name = ResolveText(item.name, TextContextSnapshot::Source());
            names.Append(name ? name.Value().value.View() : StringView("?"));
        }

        return bench.timing.Revision() != revision && names.View() == expected;
    };
    CHECK(shows({.showsSections = false}, "23467"));
    CHECK(shows({.showsEvents = false}, "1457"));
    CHECK(shows({.showsEventEnds = false}, "123567"));
    CHECK(shows({.showsImmediateEvents = false}, "123456"));
    const uint64 revision = bench.timing.Revision();
    bench.timing.SetOptions({.showsImmediateEvents = false});
    CHECK(bench.timing.Revision() == revision);
}

// 찾기는 줄의 이름으로 거르고, 메뉴는 준 것만 채운다.
TEST(EditorAnimation_CompositionTimingRowFilterAndMenu) {
    TimingBench bench;
    REQUIRE(bench.ready && bench.rows.SetFilter("tim"));
    (void)bench.rows.Revision();
    REQUIRE(bench.rows.LaneCount() == 1);
    CHECK(ShowsAs(bench.rows.RowAt(0).name, "Timing"));
    REQUIRE(bench.rows.SetFilter("Upper"));
    (void)bench.rows.Revision();
    CHECK(bench.timing.LaneCount() == 0 && bench.timing.RowAt(0).name.IsEmpty());
    bench.rows.ShowAllRows();
    (void)bench.rows.Revision();
    REQUIRE(bench.rows.LaneCount() == RowCount);

    int32 filled = 0;
    bench.timing.SetRowMenu(AnimationCompositionTimingTracks::RowMenu::CreateLambda(
        [&filled](ui::MenuBuilder&) noexcept {
            ++filled;
            return Result<void>::Success();
        }));
    CHECK(ShowsAs(bench.rows.RowAt(TimingRow).menuLabel, "Timing"));
    // 채우는 쪽은 메뉴에 손대지 않으므로 문맥이 없어도 된다.
    ui::MenuBuilder menu(SharedPtr<ui::MenuContext>(), nullptr);
    REQUIRE(bench.rows.FillRowMenu(TimingRow, menu));
    CHECK(filled == 1);
}

// 섹션과 이벤트의 이름 앞에 번호를 붙인다. 툴팁의 이름은 그대로다.
TEST(EditorAnimation_CompositionTimingNumbersInTracks) {
    TimingBench bench;
    REQUIRE(bench.ready);
    bench.tracks.SetTimingNumbers(AnimationTimelineTimingNumber::CreateLambda(
        [&bench](uint32 section) noexcept { return bench.numbers.FindSection(section); }));
    bench.eventTracks.SetTimingNumbers(AnimationTimelineTimingNumber::CreateLambda(
        [&bench](uint32 event) noexcept { return bench.numbers.FindEvent(event); }));
    (void)bench.rows.Revision();
    TrackItem section;
    TrackItem event;
    const ui::TrackItemId loop = ToTrackItemId(Kind::Section, bench.edits.SectionNumber(1));
    const ui::TrackItemId hit = ToTrackItemId(Kind::Event, bench.edits.EventNumber(0));
    REQUIRE(bench.rows.FindItem(loop, section) && bench.rows.FindItem(hit, event));
    CHECK(ShowsAs(section.name, "5. Loop") && ShowsAs(event.name, "6. Hit"));
    CHECK(ShowsAs(section.toolTip, "Loop\nTime: 30\nThis section repeats itself."));

    const uint64 revision = bench.rows.Revision();
    bench.tracks.SetTimingNumbers({});
    CHECK(bench.rows.Revision() != revision);
    REQUIRE(bench.rows.FindItem(loop, section));
    CHECK(ShowsAs(section.name, "Loop"));
    // 번호를 모르는 항목은 이름만 있다.
    CHECK(ShowsAs(AnimationTimelineNumberedName(Text(Invariant("Hit")), {}), "Hit"));
}

} // namespace rocks::editor::animation_composition_timing_tracks_tests

#endif
