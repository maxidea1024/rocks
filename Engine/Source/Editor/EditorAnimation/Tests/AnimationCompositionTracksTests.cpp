#include "../Private/Composition/AnimationCompositionCurveEditing.h"
#include "../Private/Composition/AnimationCompositionEventEditing.h"
#include "../Private/Composition/AnimationCompositionRows.h"
#include "../Private/Composition/AnimationCompositionTracks.h"
#include "../Private/Curves/AnimationCurveTracks.h"
#include "../Private/Events/AnimationEventTracks.h"
#include "../Private/Timeline/AnimationTimelineRowStack.h"
#include "AnimationCompositionEditsTestBench.h"

#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreIcons.h>

// 컴포지션의 줄과 항목, 끌기와 지우기의 시험이다(Docs/Design/AnimationComposition 13.14.4절).
// 화면이 부르는 순서대로 소스를 직접 부른다.
namespace rocks::editor::animation_composition_tracks_tests {

using namespace animation_composition_edits_test_support;

using Kind = AnimationTimelineItemKind;
using ui::EditChange;
using ui::TrackItem;
using ui::TrackItemId;
using ui::TrackItemPart;
using ui::TrackItemPlace;

// 줄의 번호다: 머리, DefaultSlot, UpperBody.
constexpr usize Header = 0;
constexpr usize Base = 1;
constexpr usize Upper = 2;

struct TracksBench : CompositionBench {
    TracksBench() noexcept
        : tracks(edits), eventEditing(edits), eventTracks(eventEditing), curveEditing(edits),
          curveTracks(curveEditing), rows(env.allocator) {
        ready =
            ready && ConnectAnimationCompositionRows(rows, edits, tracks, eventTracks, curveTracks);
        (void)tracks.Revision();
    }

    TrackItemId Segment(uint32 track, uint32 index) const noexcept {
        return ToTrackItemId(Kind::Segment, edits.SegmentNumber(track, index));
    }

    TrackItemId Section(uint32 index) const noexcept {
        return ToTrackItemId(Kind::Section, edits.SectionNumber(index));
    }

    TrackItem Find(TrackItemId id) noexcept {
        TrackItem item;
        CHECK(tracks.FindItem(id, item));
        return item;
    }

    bool IsAt(TrackItemId id, double start, double end) noexcept {
        const TrackItem item = Find(id);
        return math::Abs(item.start - start) < 1.0e-6 && math::Abs(item.end - end) < 1.0e-6;
    }

    // 지금 자리에서 start와 end만큼 옮긴 자리다.
    TrackItemPlace Moved(TrackItemId id, double start, double end) noexcept {
        TrackItem item;
        const auto lane = tracks.FindItem(id, item);
        CHECK(lane);
        return {id, item.start + start, item.end + end, lane ? lane.Value() : 0};
    }

    // 화면이 끌기를 시작할 때 하는 일이다.
    void Begin(TrackItemId pressed) noexcept {
        Array<ui::TrackSnapTime> snaps(env.allocator);
        CHECK(tracks.ReadSnapTimes(pressed, snaps));
        rows.BeginEdit(Text());
    }

    template <usize Count>
    Result<void> Put(const TrackItemPlace (&places)[Count], EditChange change) noexcept {
        return tracks.MoveItems(Span<const TrackItemPlace>(places, Count), change);
    }

    // 놓는다. 화면은 읽은 자리를 Final로 한 번 더 준다.
    void Drop(TrackItemId id) noexcept {
        const TrackItemPlace places[] = {Moved(id, 0.0, 0.0)};
        CHECK(Put(places, EditChange::Final));
        rows.EndEdit(true);
        (void)tracks.Revision();
    }

    AnimationCompositionTracks tracks;
    AnimationCompositionEventEditing eventEditing;
    AnimationEventTracks eventTracks;
    AnimationCompositionCurveEditing curveEditing;
    AnimationCurveTracks curveTracks;
    AnimationTimelineRowStack rows;
};

TEST(EditorAnimation_CompositionTracksRows) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    REQUIRE(tracks.LaneCount() == 3);
    AnimationTimelineRow header = tracks.RowAt(Header);
    CHECK(ShowsAs(header.name, "Composition (DefaultGroup)") && header.depth == 0);
    CHECK(header.hasChildren && !header.isCollapsed && header.menuLabel.IsEmpty());
    AnimationTimelineRow upper = tracks.RowAt(Upper);
    CHECK(ShowsAs(upper.name, "DefaultGroup.UpperBody") && upper.depth == 1);
    CHECK(!upper.hasChildren && upper.icon == ui::icons::Warning && !upper.iconToolTip.IsEmpty());
    CHECK(tracks.RowAt(Base).icon == ui::VectorImageKey{} && tracks.RowAt(9).name.IsEmpty());
    CHECK(tracks.LaneAt(Header).hasMarkers && tracks.LaneAt(Header).height == 24.0f);
    CHECK(tracks.LaneAt(Base).tiers == 2 && tracks.LaneAt(Base).height == 48.0f);
    CHECK(!tracks.TrackAt(Header).HasValue() && *tracks.TrackAt(Upper) == 1);
    CHECK(*tracks.LaneOfTrack(1) == Upper && !tracks.LaneOfTrack(9).HasValue());

    // 바뀐 것이 없으면 번호도 그대로다.
    uint64 revision = tracks.Revision();
    CHECK(tracks.Revision() == revision);
    // 줄의 메뉴는 채울 것이 있을 때만 있다.
    tracks.SetRowMenu(AnimationCompositionRowMenu::CreateLambda(
        [](uint32, ui::MenuBuilder&) noexcept { return Result<void>::Success(); }));
    CHECK(tracks.Revision() != revision && ShowsAs(tracks.RowAt(Base).menuLabel, "Slot"));
    CHECK(tracks.RowAt(Header).menuLabel.IsEmpty());

    // 스켈레톤에 없는 슬롯은 그룹이 없다.
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].slot = bench.N("Nowhere");
        return true;
    }));
    revision = tracks.Revision();
    CHECK(ShowsAs(tracks.RowAt(Base).name, "Nowhere"));
    CHECK(tracks.RowAt(Base).icon == ui::icons::Error);
    CHECK(ShowsAs(tracks.RowAt(Header).name, "Composition"));

    // 읽기 전용이면 모든 줄이 그렇다.
    bench.document->SetReadOnly(true);
    CHECK(tracks.Revision() != revision);
    CHECK(tracks.LaneAt(Header).readOnly && tracks.LaneAt(Base).readOnly);
    bench.document->SetReadOnly(false);
}

TEST(EditorAnimation_CompositionTracksCollapseAndFilter) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    const TrackItemId walk = bench.Segment(0, 0);
    TrackItem item;
    tracks.SetCollapsed(Base, true);
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 3);
    tracks.SetCollapsed(Header, true);
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1 && tracks.RowAt(Header).isCollapsed);
    // 보이지 않는 항목은 찾을 수 없다. 화면이 선택에서 뺀다.
    CHECK(tracks.FindItem(walk, item).Error() == ErrorCode::NotFound);
    CHECK(tracks.FindItem(bench.Section(0), item));

    // 거르는 동안에는 접은 것도 보인다.
    REQUIRE(tracks.SetFilter("upperb"));
    (void)tracks.Revision();
    REQUIRE(tracks.LaneCount() == 2);
    CHECK(*tracks.TrackAt(1) == 1 && !tracks.RowAt(Header).hasChildren);
    REQUIRE(tracks.SetFilter("group.default"));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 2 && *tracks.TrackAt(1) == 0);
    REQUIRE(tracks.SetFilter("composition"));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1 && tracks.HeaderLane().HasValue());
    REQUIRE(tracks.SetFilter("zzz"));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 0 && !tracks.HeaderLane().HasValue());
    CHECK(tracks.FindItem(bench.Section(0), item).Error() == ErrorCode::NotFound);

    // 찾기를 지우면 접힌 상태로 돌아간다.
    REQUIRE(tracks.SetFilter(""));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1);
    tracks.SetCollapsed(Header, false);
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 3);
}

TEST(EditorAnimation_CompositionTracksItems) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    Array<TrackItem> items(bench.env.allocator);
    REQUIRE(tracks.ReadItems(Header, {0.0, 0.5}, items) && items.Size() == 1);
    CHECK(items[0].id == bench.Section(0) && items[0].kind == ui::TrackItemKind::Marker);
    CHECK(ShowsAs(items[0].name, "Default") && items[0].icon == ui::icons::ChevronRight);
    CHECK(ShowsAs(items[0].iconToolTip, "Next section: Loop"));
    CHECK(bench.Find(bench.Section(1)).icon ==
          ui::VectorImageKey::FromPath("AnimationPreview/Loop"));

    // 겹치는 막대만 준다.
    items.Clear();
    REQUIRE(tracks.ReadItems(Base, {1.25, 1.75}, items) && items.Size() == 1);
    CHECK(items[0].id == bench.Segment(0, 1) && items[0].tier == 1);
    CHECK(items[0].start == 1.0 && items[0].end == 2.0 && ShowsAs(items[0].name, "Run"));
    items.Clear();
    REQUIRE(tracks.ReadItems(9, {0.0, 9.0}, items));
    CHECK(items.IsEmpty());
    CHECK(ShowsAs(bench.Find(bench.Segment(0, 2)).toolTip,
                  "Jog\nStart: 60, length: 15\nAnimation range: 0 \xE2\x80\x93 15"));
    tracks.SetTimeDisplay(ui::TimeDisplay::Seconds);
    CHECK(ShowsAs(bench.Find(bench.Section(1)).toolTip,
                  "Loop\nTime: 1.00s\nThis section repeats itself."));

    // 배율과 반복은 1이 아닐 때만 이름에 붙는다. 문제는 아이콘과 툴팁에 있다.
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[0].playRate = 2.0f;
        composition.slotTracks[0].segments[0].loopCount = 3;
        composition.slotTracks[0].segments[1].clipEndTime = 4.0f;
        composition.sections[1].nextSection = bench.N("Nowhere");
        return true;
    }));
    (void)tracks.Revision();
    CHECK(ShowsAs(bench.Find(bench.Segment(0, 0)).name, "Walk \xC3\x97"
                                                        "2 \xE2\x86\xBB"
                                                        "3"));
    const TrackItem run = bench.Find(bench.Segment(0, 1));
    CHECK(run.icon == ui::icons::Error && !run.iconToolTip.IsEmpty());
    CHECK(run.color == ui::ColorRef::FromTheme(ui::ThemeSlot::AccentOrange));
    CHECK(bench.Find(bench.Segment(0, 0)).color ==
          ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGreen));
    CHECK(bench.Find(bench.Section(1)).icon == ui::icons::Error);
}

TEST(EditorAnimation_CompositionTracksCanMove) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    const TrackItemId none = TrackItemId::None;
    const TrackItemId walk = bench.Segment(0, 0);
    const TrackItemId run = bench.Segment(0, 1);
    const TrackItemId loop = bench.Section(1);
    // 첫 섹션은 늘 0초다. 키보드로는 섹션만 옮긴다.
    CHECK(!tracks.CanMove(bench.Section(0), bench.Section(0), TrackItemPart::Body));
    CHECK(tracks.CanMove(loop, loop, TrackItemPart::Body));
    CHECK(tracks.CanMove(none, loop, TrackItemPart::Body));
    CHECK(!tracks.CanMove(none, walk, TrackItemPart::Body));
    // 같은 종류만 함께 옮긴다.
    CHECK(tracks.CanMove(walk, run, TrackItemPart::Body));
    CHECK(!tracks.CanMove(walk, loop, TrackItemPart::Body));
    CHECK(!tracks.CanMove(loop, walk, TrackItemPart::Body));
    // 자르기는 누른 막대 하나다.
    CHECK(tracks.CanMove(walk, walk, TrackItemPart::Start));
    CHECK(!tracks.CanMove(walk, run, TrackItemPart::End));

    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[0].playRate = 0.0f;
        return true;
    }));
    (void)tracks.Revision();
    CHECK(!tracks.CanMove(walk, walk, TrackItemPart::Start));
    CHECK(tracks.CanMove(walk, walk, TrackItemPart::Body));
}

TEST(EditorAnimation_CompositionTracksMoveSegments) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    const TrackItemId walk = bench.Segment(0, 0);
    const TrackItemId run = bench.Segment(0, 1);
    bench.Begin(walk);
    const TrackItemPlace places[] = {bench.Moved(walk, 1.25, 1.25)};
    REQUIRE(bench.Put(places, EditChange::Interactive));
    // 끄는 막대는 포인터를 따라오고, 나머지는 놓았을 때의 자리다.
    CHECK(bench.IsAt(walk, 1.25, 2.25) && bench.IsAt(run, 0.0, 1.0));
    CHECK(bench.Order(0, "Run,Walk,Jog") && bench.History().UndoCount() == 0);
    // 끄는 것이 위에 그려진다.
    Array<TrackItem> items(bench.env.allocator);
    REQUIRE(tracks.ReadItems(Base, {0.0, 9.0}, items) && items.Size() == 3);
    CHECK(items[2].id == walk);
    bench.Drop(walk);
    CHECK(bench.IsAt(walk, 1.0, 2.0) && bench.IsAt(run, 0.0, 1.0));
    CHECK(bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Move Segment");

    // 순서가 바뀌지 않으면 기록이 없다.
    bench.Begin(walk);
    const TrackItemPlace nudged[] = {bench.Moved(walk, 0.25, 0.25)};
    REQUIRE(bench.Put(nudged, EditChange::Interactive));
    CHECK(bench.IsAt(walk, 1.25, 2.25));
    bench.Drop(walk);
    CHECK(bench.IsAt(walk, 1.0, 2.0) && bench.History().UndoCount() == 1);

    // 취소하면 화면이 처음 자리를 Final로 준다.
    bench.Begin(walk);
    const TrackItemPlace home[] = {bench.Moved(walk, 0.0, 0.0)};
    const TrackItemPlace away[] = {bench.Moved(walk, 5.0, 5.0)};
    REQUIRE(bench.Put(away, EditChange::Interactive) && bench.Put(home, EditChange::Final));
    bench.rows.EndEdit(false);
    CHECK(bench.IsAt(walk, 1.0, 2.0) && bench.History().UndoCount() == 1);
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_CompositionTracksMoveManyByThePressedOne) {
    TracksBench bench;
    REQUIRE(bench.ready);
    // UpperBody에 하나 더 있어야 순서가 바뀐다.
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        return composition.slotTracks[1]
            .segments.TryPushBack(CompositionBench::Segment(0, 1.0f))
            .IsOk();
    }));
    (void)bench.tracks.Revision();
    const TrackItemId walk = bench.Segment(0, 0);
    const TrackItemId jog = bench.Segment(1, 0);
    bench.Begin(jog);
    // 화면은 항목마다 따로 프레임에 맞추므로 이동량이 다를 수 있다. 누른 Jog의 것을 쓴다.
    const TrackItemPlace places[] = {bench.Moved(walk, 1.3, 1.3), bench.Moved(jog, 1.25, 1.25)};
    REQUIRE(bench.Put(places, EditChange::Interactive));
    CHECK(bench.IsAt(walk, 1.25, 2.25) && bench.IsAt(jog, 1.25, 2.25));
    REQUIRE(bench.Put(places, EditChange::Final));
    bench.rows.EndEdit(true);
    (void)bench.tracks.Revision();
    CHECK(bench.Order(0, "Run,Walk,Jog") && bench.Order(1, "Walk,Jog"));
    CHECK(bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Move Segments");
}

TEST(EditorAnimation_CompositionTracksTrimSegments) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    const TrackItemId walk = bench.Segment(0, 0);
    const TrackItemId run = bench.Segment(0, 1);
    const TrackItemId loop = bench.Section(1);
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.sections[1].linkMethod = AnimationLinkMethod::Relative;
        composition.sections[1].linkSlot = bench.N("DefaultSlot");
        return true;
    }));
    (void)tracks.Revision();
    const double before = bench.Find(walk).end;
    // 앞 끝을 끄는 동안 막대의 뒤 끝과 나머지는 처음 자리에 있다.
    bench.Begin(walk);
    const TrackItemPlace start[] = {bench.Moved(walk, 0.25, 0.0)};
    REQUIRE(bench.Put(start, EditChange::Interactive));
    CHECK(bench.IsAt(walk, 0.25, 1.0) && bench.Find(walk).end == before);
    CHECK(bench.IsAt(run, 1.0, 2.0) && bench.IsAt(loop, 1.0, 1.0));
    // 클립의 처음을 넘지 않는다. 값이 그대로면 처음 자리 그대로다.
    const TrackItemPlace early[] = {{walk, -1.0, before, Base}};
    REQUIRE(bench.Put(early, EditChange::Interactive));
    CHECK(bench.Find(walk).start == 0.0 && bench.Find(walk).end == before);
    REQUIRE(bench.Put(start, EditChange::Interactive));
    bench.Drop(walk);
    // 놓으면 트랙이 다시 이어지고 연결된 섹션이 따라온다.
    CHECK(bench.IsAt(walk, 0.0, 0.75) && bench.IsAt(run, 0.75, 1.75) &&
          bench.IsAt(loop, 0.75, 0.75));
    CHECK(bench.edits.Draft().FindSegmentValue(0, 0)->clipStartTime == 0.25f);
    CHECK(bench.History().NextUndoTitle() == "Trim Segment");

    // 뒤 끝을 끌면 뒤의 막대가 바로 따라온다.
    bench.Begin(run);
    const TrackItemPlace end[] = {bench.Moved(run, 0.0, -0.5)};
    REQUIRE(bench.Put(end, EditChange::Interactive));
    CHECK(bench.IsAt(run, 0.75, 1.25) && bench.IsAt(bench.Segment(0, 2), 1.25, 1.75));
    bench.Drop(run);
    CHECK(bench.edits.Draft().FindSegmentValue(0, 1)->clipEndTime == 0.5f);
    CHECK(bench.History().UndoCount() == 2 && bench.failures == 0);
}

TEST(EditorAnimation_CompositionTracksMoveSections) {
    TracksBench bench;
    REQUIRE(bench.ready);
    const TrackItemId loop = bench.Section(1);
    bench.Begin(loop);
    // 끝의 한 프레임 앞에서 멈춘다.
    const TrackItemPlace away[] = {bench.Moved(loop, 9.0, 9.0)};
    REQUIRE(bench.Put(away, EditChange::Interactive));
    CHECK(bench.Find(loop).start < 2.5 && bench.Find(loop).start > 2.4);
    const TrackItemPlace half[] = {{loop, 0.5, 0.5, Header}};
    REQUIRE(bench.Put(half, EditChange::Interactive));
    bench.Drop(loop);
    CHECK(bench.IsAt(loop, 0.5, 0.5) && bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Move Section");

    // 키보드로 옮길 때는 화면이 ReadSnapTimes를 부르지 않는다.
    bench.rows.BeginEdit(Text());
    const TrackItemPlace step[] = {bench.Moved(loop, 0.25, 0.25)};
    REQUIRE(bench.Put(step, EditChange::Interactive));
    bench.Drop(loop);
    CHECK(bench.IsAt(loop, 0.75, 0.75) && bench.History().UndoCount() == 2);
}

TEST(EditorAnimation_CompositionTracksRemove) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    // 섹션을 모두 골랐으면 가장 이른 것이 남는다.
    Array<TrackItemId> items(bench.env.allocator);
    const TrackItemId first = bench.Section(0);
    REQUIRE(items.TryPushBack(bench.Section(1)) && items.TryPushBack(first) &&
            items.TryPushBack(bench.Segment(0, 1)));
    tracks.KeepRequired(items);
    REQUIRE(items.Size() == 2 && !items.Contains(first));
    tracks.KeepRequired(items);
    REQUIRE(items.Size() == 2);
    bench.rows.BeginEdit(Text());
    REQUIRE(bench.rows.RemoveItems(items.View()));
    bench.rows.EndEdit(true);
    (void)tracks.Revision();
    CHECK(bench.Order(0, "Walk,Jog") && bench.edits.Draft().Sections().Size() == 1);
    CHECK(bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Delete Items");

    const TrackItemId walk[] = {bench.Segment(0, 0)};
    bench.rows.BeginEdit(Text());
    REQUIRE(bench.rows.RemoveItems(Span<const TrackItemId>(walk, 1)));
    CHECK(bench.rows.RemoveItems(Span<const TrackItemId>(items.View())).Error() ==
          ErrorCode::NotFound);
    bench.rows.EndEdit(true);
    CHECK(bench.Order(0, "Jog") && bench.History().NextUndoTitle() == "Delete Segment");
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_CompositionTracksNameTheStep) {
    TracksBench bench;
    REQUIRE(bench.ready && bench.Modify([&](AnimationComposition& composition) noexcept {
        return composition.sections.TryPushBack(
                   CompositionBench::Section(bench.N("Out"), 1.5f, {})) &&
               composition.sections.TryPushBack(
                   CompositionBench::Section(bench.N("End"), 2.0f, {}));
    }));
    AnimationCompositionTracks& tracks = bench.tracks;
    (void)tracks.Revision();
    const TrackItemId loop = bench.Section(1);
    const TrackItemId out = bench.Section(2);
    const TrackItemId end = bench.Section(3);
    bench.Begin(loop);
    const TrackItemPlace places[] = {bench.Moved(loop, 0.25, 0.25), bench.Moved(out, 0.25, 0.25)};
    REQUIRE(bench.Put(places, EditChange::Interactive) && bench.Put(places, EditChange::Final));
    bench.rows.EndEdit(true);
    (void)tracks.Revision();
    CHECK(bench.IsAt(loop, 1.25, 1.25) && bench.IsAt(out, 1.75, 1.75));
    CHECK(bench.History().NextUndoTitle() == "Move Sections");

    const auto removes = [&](Span<const TrackItemId> items) noexcept {
        bench.rows.BeginEdit(Text());
        const bool done = bench.rows.RemoveItems(items).IsOk();
        bench.rows.EndEdit(true);
        (void)tracks.Revision();
        return done;
    };
    REQUIRE(removes(Span<const TrackItemId>(&end, 1)));
    CHECK(bench.History().NextUndoTitle() == "Delete Section");
    const TrackItemId sections[] = {loop, out};
    REQUIRE(removes(Span<const TrackItemId>(sections, 2)));
    CHECK(bench.History().NextUndoTitle() == "Delete Sections");
    const TrackItemId segments[] = {bench.Segment(0, 0), bench.Segment(1, 0)};
    REQUIRE(removes(Span<const TrackItemId>(segments, 2)));
    CHECK(bench.History().NextUndoTitle() == "Delete Segments");
    CHECK(bench.History().UndoCount() == 4 && bench.failures == 0);
}

TEST(EditorAnimation_CompositionTracksSnapTimes) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    Array<ui::TrackSnapTime> snaps(bench.env.allocator);
    // 섹션 둘과 세그먼트 넷의 양 끝이다.
    REQUIRE(tracks.ReadSnapTimes(bench.Segment(0, 0), snaps));
    CHECK(snaps.Size() == 10 && snaps[1].time == 1.0 && snaps[1].id == bench.Section(1));
    // 섹션끼리는 붙지 않는다.
    snaps.Clear();
    REQUIRE(tracks.ReadSnapTimes(bench.Section(1), snaps));
    CHECK(snaps.Size() == 8 && snaps[1].time == 1.0 && snaps[1].id == bench.Segment(0, 0));
    tracks.SetSnapping({.sections = true, .segments = false});
    snaps.Clear();
    REQUIRE(tracks.ReadSnapTimes(bench.Segment(0, 0), snaps));
    CHECK(snaps.Size() == 2);
    tracks.SetSnapping({.sections = false, .segments = false});
    snaps.Clear();
    REQUIRE(tracks.ReadSnapTimes(bench.Segment(0, 0), snaps));
    CHECK(snaps.IsEmpty());
}

TEST(EditorAnimation_CompositionTracksRefuseWrites) {
    TracksBench bench;
    REQUIRE(bench.ready);
    const TrackItemId walk = bench.Segment(0, 0);
    const TrackItemPlace moved[] = {bench.Moved(walk, 5.0, 5.0)};
    // 묶음 밖의 쓰기와 다른 화면이 연 묶음이다.
    CHECK(bench.Put(moved, EditChange::Final).Error() == ErrorCode::Unsupported);
    REQUIRE(bench.edits.BeginEdit());
    bench.rows.BeginEdit(Text());
    CHECK(bench.Put(moved, EditChange::Interactive).Error() == ErrorCode::Unsupported);
    bench.rows.EndEdit(true);
    CHECK(bench.edits.IsEditing());
    bench.edits.EndEdit(false);

    bench.rows.BeginEdit(Text());
    const TrackItemPlace mixed[] = {bench.Moved(walk, 1.0, 1.0),
                                    bench.Moved(bench.Section(1), 1.0, 1.0)};
    CHECK(bench.Put(mixed, EditChange::Interactive).Error() == ErrorCode::InvalidArgument);
    const TrackItemPlace turned[] = {{walk, 2.0, 1.0, Base}};
    CHECK(bench.Put(turned, EditChange::Interactive).Error() == ErrorCode::InvalidArgument);
    const TrackItemPlace gone[] = {{ToTrackItemId(Kind::Segment, 999), 0.0, 1.0, Base}};
    CHECK(bench.Put(gone, EditChange::Interactive).Error() == ErrorCode::NotFound);
    bench.rows.EndEdit(false);
    CHECK(bench.Order(0, "Walk,Run,Jog") && bench.failures == 0);
}

TEST(EditorAnimation_CompositionTracksKeepRowsWhileDragging) {
    TracksBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionTracks& tracks = bench.tracks;
    const TrackItemId walk = bench.Segment(0, 0);
    bench.Begin(walk);
    const TrackItemPlace moved[] = {bench.Moved(walk, 5.0, 5.0)};
    REQUIRE(bench.Put(moved, EditChange::Interactive));
    tracks.SetCollapsed(Header, true);
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        return composition.slotTracks.TryRemoveAt(1).IsOk();
    }));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 3);
    // 놓으면 다시 읽고 접는다. 끌던 것은 버리고 알린다.
    bench.rows.EndEdit(true);
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1 && bench.edits.Draft().TrackCount() == 1);
    CHECK(bench.failures == 1 && bench.Order(0, "Walk,Run,Jog"));
}

} // namespace rocks::editor::animation_composition_tracks_tests
