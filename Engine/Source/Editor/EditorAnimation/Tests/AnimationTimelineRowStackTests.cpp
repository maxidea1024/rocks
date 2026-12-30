#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionCurveEditing.h"
#include "../Private/Composition/AnimationCompositionEventEditing.h"
#include "../Private/Composition/AnimationCompositionRows.h"
#include "../Private/Composition/AnimationCompositionTracks.h"
#include "../Private/Curves/AnimationCurveTracks.h"
#include "../Private/Events/AnimationEventTracks.h"
#include "../Private/Timeline/AnimationTimelineReveal.h"
#include "AnimationTimelineRowsTestBench.h"

// 여러 소스를 잇는 줄의 시험이다(Docs/Design/AnimationComposition 13.16.6·13.16.11절).
namespace animation_timeline_row_stack_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_timeline_rows_test_support;
using ui::EditChange;
using ui::TrackItemId;
using ui::TrackItemPart;
using ui::TrackItemPlace;

TEST(EditorAnimation_RowStackRejectsBadParts) {
    StackBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.Connect());
    AnimationTimelineRowStack other(bench.screen.allocator);
    const auto initialize = [&](uint32 first, uint32 second, bool isBound) noexcept {
        const AnimationTimelineRowStack::Part parts[] = {{&bench.events, first},
                                                         {&bench.curves, second}};
        AnimationTimelineRowStack::Args args;
        args.parts = Span<const AnimationTimelineRowStack::Part>(parts);
        args.beginGroup = Delegate<bool()>::CreateLambda([]() noexcept { return true; });
        args.endGroup = Delegate<void(bool)>::CreateLambda([](bool) noexcept {});
        if (isBound) {
            args.removeItems = Delegate<Result<void>(Span<const TrackItemId>)>::CreateLambda(
                [](Span<const TrackItemId>) noexcept { return Result<void>::Success(); });
        }

        return other.Initialize(Move(args));
    };
    const uint32 event = AnimationTimelineKinds(Kind::Event);
    const uint32 both = AnimationTimelineKinds(Kind::Event, Kind::Curve);
    CHECK(initialize(event, both, true).Error() == ErrorCode::InvalidArgument);
    CHECK(initialize(event, AnimationTimelineKinds(Kind::Curve), false).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(other.LaneCount() == 0 && other.Revision() == 0);
    CHECK(initialize(event, AnimationTimelineKinds(Kind::Curve), true));
    CHECK(AnimationTimelineKinds(Kind::None) == 0);
}

// 줄은 위에서부터 이어지고, 항목은 종류로 소스를 찾는다.
TEST(EditorAnimation_RowStackMapsLanes) {
    StackBench bench;
    REQUIRE(bench.ready);
    AnimationTimelineRowStack& rows = bench.rows;
    REQUIRE(rows.LaneCount() == 5);
    CHECK(ShowsAs(rows.RowAt(1).name, "Combat") && ShowsAs(rows.RowAt(2).name, "Speed"));
    CHECK(rows.RowAt(5).name.IsEmpty() && rows.RowAt(5).id == TrackItemId::None);
    CHECK(rows.LaneAt(4).height == FakeRowSource::RowHeight);
    CHECK(FindAnimationTimelineRow(rows, bench.curves.Row(2)) == Optional<usize>(usize{3}));
    CHECK(!FindAnimationTimelineRow(rows, TrackItemId::None).HasValue());
    // 번호가 같아도 종류가 다르면 다른 줄이다.
    CHECK(FindAnimationTimelineRow(rows, bench.events.Row(1)) == Optional<usize>(usize{0}));

    ui::TrackItem item;
    const auto lane = rows.FindItem(bench.curves.Item(3), item);
    REQUIRE(lane);
    CHECK(lane.Value() == 4 && item.start == 2.0);
    CHECK(rows.FindItem(bench.curves.Item(9), item).Error() == ErrorCode::NotFound);
    CHECK(rows.FindItem(ToTrackItemId(Kind::Section, 1), item).Error() == ErrorCode::NotFound);
    Array<ui::TrackItem> items(bench.screen.allocator);
    REQUIRE(rows.ReadItems(3, Interval<double>(0.0, 9.0), items));
    CHECK(items.Size() == 1 && items[0].id == bench.curves.Item(2));

    // 어느 소스가 바뀌어도 화면이 다시 읽는다.
    const uint64 revision = rows.Revision();
    rows.SetCollapsed(2, true);
    CHECK(bench.curves.isCollapsed && !bench.events.isCollapsed && rows.Revision() != revision);
    CHECK(rows.LaneCount() == 3);
    rows.ShowAllRows();
    CHECK(rows.LaneCount() == 5);
}

// 하나라도 거르지 못하면 앞의 소스도 앞의 글로 돌아간다.
TEST(EditorAnimation_RowStackFiltersTogether) {
    StackBench bench;
    REQUIRE(bench.ready && bench.rows.SetFilter("a"));
    CHECK(bench.events.filter.View() == "a" && bench.curves.filter.View() == "a");
    bench.curves.failsFilter = true;
    CHECK(bench.rows.SetFilter("b").Error() == ErrorCode::OutOfMemory);
    CHECK(bench.events.filter.View() == "a" && bench.curves.filter.View() == "a");
}

// 다른 소스의 항목은 함께 옮기지 않고, 다른 소스의 줄로도 옮기지 않는다.
TEST(EditorAnimation_RowStackMovesOneSource) {
    StackBench bench;
    REQUIRE(bench.ready);
    AnimationTimelineRowStack& rows = bench.rows;
    const TrackItemId step = bench.events.Item(1);
    const TrackItemId speed = bench.curves.Item(1);
    CHECK(rows.CanMove(speed, bench.curves.Item(2), TrackItemPart::Body));
    CHECK(!rows.CanMove(step, speed, TrackItemPart::Body));
    CHECK(rows.CanMove(TrackItemId::None, speed, TrackItemPart::Body));
    CHECK(rows.CanMoveToLane(speed, 4) && !rows.CanMoveToLane(speed, 1));

    const TrackItemPlace own[] = {{speed, 1.25, 1.25, 4}};
    const TrackItemPlace mixed[] = {{step, 0.5, 0.5, 0}, {speed, 1.25, 1.25, 2}};
    const TrackItemPlace away[] = {{speed, 1.25, 1.25, 1}};
    const auto put = [&](Span<const TrackItemPlace> places) noexcept {
        return rows.MoveItems(places, EditChange::Interactive);
    };
    // 묶음이 없으면 옮기지 않는다.
    CHECK(put(own).Error() == ErrorCode::Unsupported);
    rows.BeginEdit(Text());
    CHECK(bench.begins == 1 && bench.events.editing && bench.curves.editing);
    REQUIRE(put(own));
    REQUIRE(bench.curves.moved.Size() == 1);
    CHECK(bench.curves.moved[0].lane == 2 && bench.curves.moved[0].id == speed);
    CHECK(put(mixed).Error() == ErrorCode::Unsupported);
    CHECK(put(away).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.events.moved.IsEmpty());
    rows.EndEdit(true);
    CHECK(bench.ends == 1 && !bench.events.editing && !bench.curves.editing);

    // 붙을 시간은 모든 소스의 것이다.
    Array<ui::TrackSnapTime> snaps(bench.screen.allocator);
    REQUIRE(rows.ReadSnapTimes(speed, snaps));
    CHECK(snaps.Size() == 5);
}

// 지우기는 한 번에 하고, 남겨야 할 것은 모든 소스에 묻는다.
TEST(EditorAnimation_RowStackRemovesTogether) {
    StackBench bench;
    REQUIRE(bench.ready);
    Array<TrackItemId> items(bench.screen.allocator);
    REQUIRE(items.TryPushBack(bench.events.Item(1)) && items.TryPushBack(bench.events.Item(2)) &&
            items.TryPushBack(bench.curves.Item(1)) && items.TryPushBack(bench.curves.Item(3)));
    bench.rows.KeepRequired(items);
    REQUIRE(items.Size() == 2);
    CHECK(items[0] == bench.events.Item(2) && items[1] == bench.curves.Item(3));
    CHECK(bench.rows.RemoveItems(items.View()).Error() == ErrorCode::Unsupported);
    bench.rows.BeginEdit(Text());
    REQUIRE(bench.rows.RemoveItems(items.View()));
    bench.rows.EndEdit(true);
    CHECK(bench.removals == 1 && bench.removed.Size() == 2);
}

// 다른 화면이 연 묶음이면 모두 거절하고 닫지 않는다. 소스는 끌던 상태를 비운다.
TEST(EditorAnimation_RowStackKeepsOutOfOtherGroups) {
    StackBench bench;
    REQUIRE(bench.ready);
    bench.canBegin = false;
    bench.rows.BeginEdit(Text());
    const TrackItemPlace own[] = {{bench.curves.Item(1), 1.25, 1.25, 2}};
    CHECK(bench.rows.MoveItems(Span<const TrackItemPlace>(own), EditChange::Final).Error() ==
          ErrorCode::Unsupported);
    CHECK(!bench.curves.editing);
    bench.rows.EndEdit(true);
    CHECK(bench.ends == 0 && bench.curves.editingChanges == 1);
}

// 컴포지션의 소스를 이은 것에서 섹션과 세그먼트와 이벤트를 한 단계로 지우고 되돌린다.
TEST(EditorAnimation_RowStackRemovesEveryKind) {
    CompositionBench assets;
    AnimationCompositionTracks tracks(assets.edits);
    AnimationCompositionEventEditing eventEditing(assets.edits);
    AnimationEventTracks eventTracks(eventEditing);
    AnimationCompositionCurveEditing curveEditing(assets.edits);
    AnimationCurveTracks curveTracks(curveEditing);
    AnimationTimelineRowStack rows(assets.env.allocator);
    REQUIRE(assets.ready &&
            ConnectAnimationCompositionRows(rows, assets.edits, tracks, eventTracks, curveTracks));
    (void)rows.Revision();
    const TrackItemId items[] = {ToTrackItemId(Kind::Section, assets.edits.SectionNumber(1)),
                                 ToTrackItemId(Kind::Segment, assets.edits.SegmentNumber(0, 0)),
                                 ToTrackItemId(Kind::Event, assets.edits.EventNumber(0))};
    const usize steps = assets.History().UndoCount();
    rows.BeginEdit(Text());
    REQUIRE(rows.RemoveItems(Span<const TrackItemId>(items)));
    rows.EndEdit(true);
    CHECK(assets.Order(0, "Run,Jog") && assets.edits.Stored().Sections().Size() == 1);
    CHECK(assets.edits.Stored().Events().Events().IsEmpty());
    CHECK(assets.History().UndoCount() == steps + 1);
    CHECK(assets.History().NextUndoTitle() == "Delete Items");
    REQUIRE(assets.History().Undo());
    (void)rows.Revision();
    CHECK(assets.Order(0, "Walk,Run,Jog") && assets.edits.Stored().Sections().Size() == 2 &&
          assets.edits.Stored().Events().Events().Size() == 1);
    // 줄은 고를 수 있는 항목이 아니다.
    CHECK(KindOfTrackItem(rows.RowAt(1).id) == Kind::Track &&
          FindAnimationCompositionTrack(rows, 1) == Optional<uint32>(assets.edits.TrackNumber(0)) &&
          !FindAnimationCompositionTrack(rows, 0).HasValue());
}

} // namespace animation_timeline_row_stack_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
