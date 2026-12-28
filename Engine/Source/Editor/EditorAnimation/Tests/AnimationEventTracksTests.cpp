#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Timeline/AnimationTimelineRowCell.h"
#include "../Private/Timeline/AnimationTimelineRowList.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 이벤트의 줄과 항목, 끌기의 시험이다(Docs/Design/AnimationComposition 13.16.7·13.16.11절). 앞의
// 것은 화면이 부르는 순서대로 소스를 직접 부르고, 뒤의 것은 타임라인 화면을 포인터로 다룬다.
namespace animation_event_tracks_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_commands_test_support;
using ui::EditChange;
using ui::TrackItem;
using ui::TrackItemId;
using ui::TrackItemPart;
using ui::TrackItemPlace;

// 이벤트 소스만의 줄의 번호다.
constexpr usize Top = 0;
constexpr usize CombatRow = 1;
constexpr usize SoundsRow = 2;

// 트랙 Combat와 Sounds가 있다. 시간의 순서로 Combat의 Hit(1.5초)와, Sounds의 구간 Swing(1.75–2초),
// 이름 없는 종류 Step(2.25초, 즉시)이다. 컴포지션은 2.5초다.
struct EventBench : CompositionBench {
    EventBench() noexcept : editing(edits), tracks(editing) {
        ready = ready && Modify([this](AnimationComposition& composition) noexcept {
                    ClipEvent swing;
                    swing.name = N("Swing");
                    swing.type = N("Trail");
                    swing.time = 1.75f;
                    swing.duration = 0.25f;
                    swing.track = 1;
                    ClipEvent step;
                    step.type = N("Step");
                    step.time = 2.25f;
                    step.track = 1;
                    step.immediate = true;
                    return composition.eventTracks.TryPushBack(N("Sounds")).IsOk() &&
                           composition.events.TryPushBack(Move(swing)).IsOk() &&
                           composition.events.TryPushBack(Move(step)).IsOk();
                });
        (void)tracks.Revision();
    }

    TrackItemId Id(uint32 event) const noexcept {
        return ToTrackItemId(Kind::Event, edits.EventNumber(event));
    }

    TrackItem Find(TrackItemId id) noexcept {
        TrackItem item;
        CHECK(tracks.FindItem(id, item));
        return item;
    }

    bool IsAt(TrackItemId id, usize lane, double start, double end) noexcept {
        TrackItem item;
        const auto found = tracks.FindItem(id, item);
        return found && found.Value() == lane && math::Abs(item.start - start) < 1.0e-6 &&
               math::Abs(item.end - end) < 1.0e-6;
    }

    // 지금 자리에서 start와 end만큼 옮기고 lane에 둔 자리다.
    TrackItemPlace Moved(TrackItemId id, double start, double end, usize lane) noexcept {
        const TrackItem item = Find(id);
        return {id, item.start + start, item.end + end, lane};
    }

    void Begin(TrackItemId pressed) noexcept {
        Array<ui::TrackSnapTime> snaps(env.allocator);
        CHECK(tracks.ReadSnapTimes(pressed, snaps));
        CHECK(edits.BeginEdit());
        tracks.SetEditing(true);
    }

    void End(bool applied) noexcept {
        edits.EndEdit(applied);
        tracks.SetEditing(false);
        (void)tracks.Revision();
    }

    Result<void> Put(const TrackItemPlace& place) noexcept {
        return tracks.MoveItems(Span<const TrackItemPlace>(&place, 1), EditChange::Interactive);
    }

    AnimationCompositionEventEditing editing;
    AnimationEventTracks tracks;
};

TEST(EditorAnimation_EventTracksRows) {
    EventBench bench;
    REQUIRE(bench.ready);
    AnimationEventTracks& tracks = bench.tracks;
    REQUIRE(tracks.LaneCount() == 3);
    AnimationTimelineRow header = tracks.RowAt(Top);
    CHECK(ShowsAs(header.name, "Events (3)") && header.hasChildren && !header.canRename);
    CHECK(header.id == TrackItemId::None && header.menuLabel.IsEmpty());
    AnimationTimelineRow combat = tracks.RowAt(CombatRow);
    CHECK(ShowsAs(combat.name, "Combat") && combat.depth == 1 && combat.canRename);
    CHECK(combat.id == ToTrackItemId(Kind::EventTrack, bench.edits.EventTrackNumber(0)));
    CHECK(tracks.LaneAt(CombatRow).keyNames && tracks.LaneAt(CombatRow).keepOverlappedKeys);
    CHECK(!tracks.LaneAt(Top).keyNames && tracks.RowAt(9).name.IsEmpty());

    // 메뉴는 머리 줄과 트랙 줄에 모두 있다.
    Optional<uint32> asked(7u);
    tracks.SetRowMenu(AnimationEventRowMenu::CreateLambda(
        [&asked](const Optional<uint32>& track, ui::MenuBuilder&) noexcept {
            asked = track;
            return Result<void>::Success();
        }));
    CHECK(ShowsAs(tracks.RowAt(Top).menuLabel, "Track") &&
          ShowsAs(tracks.RowAt(SoundsRow).menuLabel, "Track"));
    // 채우는 쪽은 메뉴에 손대지 않으므로 문맥이 없어도 된다.
    ui::MenuBuilder menu(SharedPtr<ui::MenuContext>(), nullptr);
    REQUIRE(tracks.FillRowMenu(Top, menu));
    CHECK(!asked.HasValue());
    REQUIRE(tracks.FillRowMenu(SoundsRow, menu));
    CHECK(asked == Optional<uint32>(bench.edits.EventTrackNumber(1)));

    bench.document->SetReadOnly(true);
    (void)tracks.Revision();
    CHECK(!tracks.RowAt(CombatRow).canRename && tracks.LaneAt(CombatRow).readOnly);
    bench.document->SetReadOnly(false);
}

TEST(EditorAnimation_EventTracksCollapseAndFilter) {
    EventBench bench;
    REQUIRE(bench.ready);
    AnimationEventTracks& tracks = bench.tracks;
    TrackItem item;
    tracks.SetCollapsed(Top, true);
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1 && tracks.RowAt(Top).isCollapsed);
    CHECK(tracks.FindItem(bench.Id(0), item).Error() == ErrorCode::NotFound);

    // 거르는 동안에는 접은 것도 보인다.
    REQUIRE(tracks.SetFilter("SOUND"));
    (void)tracks.Revision();
    REQUIRE(tracks.LaneCount() == 2);
    CHECK(tracks.TrackAt(1) == Optional<uint32>(1u) && !tracks.RowAt(Top).hasChildren);
    CHECK(!tracks.LaneOfTrack(0).HasValue());
    REQUIRE(tracks.SetFilter("events"));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1);
    REQUIRE(tracks.SetFilter("zzz"));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 0);
    tracks.ShowAllRows();
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 3 && !tracks.RowAt(Top).isCollapsed);
}

TEST(EditorAnimation_EventTracksItems) {
    EventBench bench;
    REQUIRE(bench.ready);
    AnimationEventTracks& tracks = bench.tracks;
    Array<TrackItem> items(bench.env.allocator);
    REQUIRE(tracks.ReadItems(Top, {0.0, 9.0}, items) && items.IsEmpty());
    REQUIRE(tracks.ReadItems(SoundsRow, {1.9, 9.0}, items) && items.Size() == 2);
    CHECK(items[0].id == bench.Id(1) && items[0].kind == ui::TrackItemKind::Bar);
    CHECK(ShowsAs(items[0].name, "Swing") && items[0].icon == ui::VectorImageKey{});
    CHECK(ShowsAs(items[0].toolTip, "Swing\nType: Trail\nStart: 53, length: 8"));
    // 이름이 없으면 종류다. 즉시 이벤트는 아이콘이 있다.
    CHECK(items[1].kind == ui::TrackItemKind::Key && ShowsAs(items[1].name, "Step"));
    CHECK(items[1].icon == ui::VectorImageKey::FromPath("AnimationTimeline/Immediate"));
    CHECK(!items[1].iconToolTip.IsEmpty());
    items.Clear();
    REQUIRE(tracks.ReadItems(SoundsRow, {2.1, 2.2}, items));
    CHECK(items.IsEmpty());

    tracks.SetTimeDisplay(ui::TimeDisplay::Seconds);
    CHECK(ShowsAs(bench.Find(bench.Id(0)).toolTip, "Hit\nTime: 1.50s"));
    // 없는 트랙의 이벤트는 마지막 줄에 있고 문제가 보인다. 이름도 종류도 없으면 None이다.
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.events[0].track = -1;
        composition.events[0].name = Name{};
        return true;
    }));
    (void)tracks.Revision();
    const TrackItem lost = bench.Find(bench.Id(0));
    CHECK(bench.IsAt(bench.Id(0), SoundsRow, 1.5, 1.5) && ShowsAs(lost.name, "None"));
    CHECK(lost.icon == ui::icons::Error && !lost.iconToolTip.IsEmpty());
}

TEST(EditorAnimation_EventTracksCanMove) {
    EventBench bench;
    REQUIRE(bench.ready);
    AnimationEventTracks& tracks = bench.tracks;
    const TrackItemId hit = bench.Id(0);
    const TrackItemId swing = bench.Id(1);
    CHECK(tracks.CanMove(TrackItemId::None, hit, TrackItemPart::Body));
    CHECK(tracks.CanMove(swing, hit, TrackItemPart::Body));
    CHECK(tracks.CanMove(hit, hit, TrackItemPart::Icon));
    // 끝을 끄는 것은 누른 구간 하나다.
    CHECK(tracks.CanMove(swing, swing, TrackItemPart::End));
    CHECK(!tracks.CanMove(hit, hit, TrackItemPart::End));
    CHECK(!tracks.CanMove(swing, hit, TrackItemPart::Start));
    const TrackItemId section = ToTrackItemId(Kind::Section, bench.edits.SectionNumber(1));
    CHECK(!tracks.CanMove(section, hit, TrackItemPart::Body));
    CHECK(!tracks.CanMove(section, section, TrackItemPart::Body));
    CHECK(tracks.CanMoveToLane(hit, SoundsRow) && !tracks.CanMoveToLane(hit, Top) &&
          !tracks.CanMoveToLane(hit, 9));
}

TEST(EditorAnimation_EventTracksMoveInTimeAndTrack) {
    EventBench bench;
    REQUIRE(bench.ready);
    const TrackItemId hit = bench.Id(0);
    const TrackItemId swing = bench.Id(1);
    bench.Begin(hit);
    REQUIRE(bench.Put(bench.Moved(hit, -0.5, -0.5, SoundsRow)));
    CHECK(bench.IsAt(hit, SoundsRow, 1.0, 1.0) && bench.History().UndoCount() == 0);
    bench.End(true);
    CHECK(bench.IsAt(hit, SoundsRow, 1.0, 1.0) && bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Move Event");

    // 줄만 바꾼 것도 옮긴 것이다. 구간은 길이를 지킨다.
    bench.Begin(swing);
    REQUIRE(bench.Put(bench.Moved(swing, 0.0, 0.0, CombatRow)));
    bench.End(true);
    CHECK(bench.IsAt(swing, CombatRow, 1.75, 2.0) && bench.History().UndoCount() == 2);

    // 끝을 넘지 않는다.
    bench.Begin(swing);
    REQUIRE(bench.Put(bench.Moved(swing, 5.0, 5.0, CombatRow)));
    CHECK(bench.IsAt(swing, CombatRow, 2.25, 2.5));
    // 제자리로 가져오면 기록이 없다.
    REQUIRE(bench.Put({swing, 1.75, 2.0, CombatRow}));
    bench.End(true);
    CHECK(bench.IsAt(swing, CombatRow, 1.75, 2.0) && bench.History().UndoCount() == 2);

    bench.Begin(swing);
    REQUIRE(bench.Put(bench.Moved(swing, 0.25, 0.25, CombatRow)));
    bench.End(false);
    CHECK(bench.IsAt(swing, CombatRow, 1.75, 2.0) && bench.History().UndoCount() == 2);
    REQUIRE(bench.History().Undo() && bench.History().Undo());
    (void)bench.tracks.Revision();
    CHECK(bench.IsAt(hit, CombatRow, 1.5, 1.5) && bench.IsAt(swing, SoundsRow, 1.75, 2.0));
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_EventTracksMoveManyByThePressedOne) {
    EventBench bench;
    REQUIRE(bench.ready);
    const TrackItemId hit = bench.Id(0);
    const TrackItemId swing = bench.Id(1);
    bench.Begin(swing);
    // 화면은 항목마다 따로 프레임에 맞추므로 이동량이 다를 수 있다. 누른 Swing의 것을 쓴다.
    const TrackItemPlace places[] = {bench.Moved(hit, -0.3, -0.3, CombatRow),
                                     bench.Moved(swing, -0.25, -0.25, SoundsRow)};
    REQUIRE(bench.tracks.MoveItems(Span<const TrackItemPlace>(places), EditChange::Final));
    bench.End(true);
    CHECK(bench.IsAt(hit, CombatRow, 1.25, 1.25) && bench.IsAt(swing, SoundsRow, 1.5, 1.75));
    CHECK(bench.History().NextUndoTitle() == "Move Events");
}

// 거른 화면의 줄은 트랙의 자리와 다르다.
TEST(EditorAnimation_EventTracksMoveWhileFiltered) {
    EventBench bench;
    REQUIRE(bench.ready && bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.events[0].track = 2;
        return composition.eventTracks.TryPushBack(bench.N("Combo")).IsOk();
    }));
    REQUIRE(bench.tracks.SetFilter("comb"));
    (void)bench.tracks.Revision();
    REQUIRE(bench.tracks.LaneCount() == 3);
    const TrackItemId hit = bench.Id(0);
    REQUIRE(bench.IsAt(hit, 2, 1.5, 1.5));
    bench.Begin(hit);
    REQUIRE(bench.Put(bench.Moved(hit, 0.0, 0.0, 1)));
    bench.End(true);
    CHECK(bench.edits.Draft().Events().Events()[0].track == 0 && bench.IsAt(hit, 1, 1.5, 1.5));
}

// 없는 트랙의 이벤트는 옮기면 보이던 줄의 것이 된다. 옮기지 않으면 그대로다.
TEST(EditorAnimation_EventTracksMoveFixesALostTrack) {
    EventBench bench;
    REQUIRE(bench.ready && bench.Modify([](AnimationComposition& composition) noexcept {
        composition.events[0].track = 40;
        return true;
    }));
    (void)bench.tracks.Revision();
    const TrackItemId hit = bench.Id(0);
    bench.Begin(hit);
    REQUIRE(bench.Put(bench.Moved(hit, 0.0, 0.0, SoundsRow)));
    bench.End(true);
    CHECK(bench.History().UndoCount() == 0);
    bench.Begin(hit);
    REQUIRE(bench.Put(bench.Moved(hit, 0.125, 0.125, SoundsRow)));
    bench.End(true);
    CHECK(bench.edits.Draft().Events().Events()[0].track == 1 && bench.failures == 0);
}

TEST(EditorAnimation_EventTracksTrim) {
    EventBench bench;
    REQUIRE(bench.ready);
    const TrackItemId swing = bench.Id(1);
    bench.Begin(swing);
    REQUIRE(bench.Put(bench.Moved(swing, 0.0, 0.25, SoundsRow)));
    CHECK(bench.IsAt(swing, SoundsRow, 1.75, 2.25));
    bench.End(true);
    CHECK(bench.History().NextUndoTitle() == "Trim Event");
    bench.Begin(swing);
    REQUIRE(bench.Put({swing, 1.5, 2.25, SoundsRow}));
    bench.End(true);
    CHECK(bench.IsAt(swing, SoundsRow, 1.5, 2.25) && bench.History().UndoCount() == 2);

    // 한 프레임보다 짧아지지 않는다. 뒤집히지도 않는다.
    bench.Begin(swing);
    REQUIRE(bench.Put({swing, 2.25, 2.25, SoundsRow}));
    const TrackItem shortest = bench.Find(swing);
    CHECK(math::Abs(shortest.end - shortest.start - 1.0 / 30.0) < 1.0e-5);
    CHECK(math::Abs(shortest.end - 2.25) < 1.0e-6);
    bench.End(false);
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_EventTracksSnapTimes) {
    EventBench bench;
    REQUIRE(bench.ready);
    Array<ui::TrackSnapTime> snaps(bench.env.allocator);
    REQUIRE(bench.tracks.ReadSnapTimes(bench.Id(0), snaps));
    CHECK(snaps.IsEmpty());
    // 시작 셋과 구간의 끝 하나다.
    bench.tracks.SetSnapsToEvents(true);
    REQUIRE(bench.tracks.ReadSnapTimes(bench.Id(0), snaps) && snaps.Size() == 4);
    CHECK(snaps[0].time == 1.5 && snaps[1].time == 1.75 && snaps[2].time == 2.0 &&
          snaps[2].id == bench.Id(1) && snaps[3].time == 2.25);
}

TEST(EditorAnimation_EventTracksRefuseWrites) {
    EventBench bench;
    REQUIRE(bench.ready);
    const TrackItemId hit = bench.Id(0);
    // 묶음 밖의 쓰기다.
    CHECK(bench.Put({hit, 1.0, 1.0, CombatRow}).Error() == ErrorCode::Unsupported);
    bench.Begin(hit);
    CHECK(bench.Put({hit, 1.0, 1.0, Top}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Put({hit, 1.0, 1.0, 9}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Put({hit, 1.0, 0.5, CombatRow}).Error() == ErrorCode::InvalidArgument);
    const TrackItemId gone = ToTrackItemId(Kind::Event, 999);
    CHECK(bench.Put({gone, 1.0, 1.0, CombatRow}).Error() == ErrorCode::NotFound);
    CHECK(bench.tracks.RemoveItems(Span<const TrackItemId>(&hit, 1)).Error() ==
          ErrorCode::Unsupported);
    bench.End(true);
    CHECK(bench.IsAt(hit, CombatRow, 1.5, 1.5) && bench.History().UndoCount() == 0);
}

TEST(EditorAnimation_EventTracksRename) {
    EventBench bench;
    REQUIRE(bench.ready);
    AnimationEventTracks& tracks = bench.tracks;
    const TrackItemId sounds = tracks.RowAt(SoundsRow).id;
    CHECK(tracks.RenameProblem(sounds, "Hits").IsEmpty());
    CHECK(ShowsAs(tracks.RenameProblem(sounds, ""), "Enter a name for the track."));
    // 같은 이름의 트랙이 있어도 된다.
    CHECK(tracks.RenameProblem(sounds, "Combat").IsEmpty());
    tracks.RenameRow(sounds, "Hits");
    (void)tracks.Revision();
    CHECK(ShowsAs(tracks.RowAt(SoundsRow).name, "Hits") && tracks.RowAt(SoundsRow).id == sounds);
    CHECK(bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Rename Event Track");
    // 그대로인 이름과 없어진 줄은 기록하지 않는다.
    tracks.RenameRow(sounds, "Hits");
    tracks.RenameRow(ToTrackItemId(Kind::EventTrack, 999), "Lost");
    tracks.RenameRow(ToTrackItemId(Kind::Track, NumberOfTrackItem(sounds)), "Slot");
    CHECK(bench.History().UndoCount() == 1 && bench.failures == 0);
}

// 세그먼트의 앞 끝을 자르는 동안 연결된 이벤트도 처음 자리에 있다.
TEST(EditorAnimation_EventTracksHoldStillWhileTrimming) {
    EventBench bench;
    REQUIRE(bench.ready && bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.events[0].linkMethod = AnimationLinkMethod::Relative;
        composition.events[0].linkSlot = bench.N("DefaultSlot");
        return true;
    }));
    (void)bench.tracks.Revision();
    const TrackItemId hit = bench.Id(0);
    const auto trim =
        AnimationCompositionDraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
            return draft.TrimSegment(0, 0, AnimationCompositionSegmentEdge::Front, 0.25);
        });
    REQUIRE(bench.edits.BeginEdit());
    REQUIRE(bench.edits.Preview("Trim Segment", trim, AnimationCompositionShownTimes::Stored));
    (void)bench.tracks.Revision();
    CHECK(bench.IsAt(hit, CombatRow, 1.5, 1.5));
    REQUIRE(bench.edits.Preview("Trim Segment", trim, AnimationCompositionShownTimes::Edited));
    CHECK(bench.IsAt(hit, CombatRow, 1.25, 1.25));
    bench.edits.EndEdit(false);
}

// 묶음이 열린 동안에는 줄이 그대로다.
TEST(EditorAnimation_EventTracksKeepRowsWhileDragging) {
    EventBench bench;
    REQUIRE(bench.ready);
    bench.Begin(bench.Id(0));
    bench.tracks.SetCollapsed(Top, true);
    (void)bench.tracks.Revision();
    CHECK(bench.tracks.LaneCount() == 3);
    bench.End(false);
    CHECK(bench.tracks.LaneCount() == 1);
}

// ---- 화면 ----

// 이벤트를 포인터로 끌고, 고른 것을 한 프레임 옮기고, 섞어 골라 함께 지운다.
TEST(EditorAnimation_EventTracksInTheTimeline) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    const usize steps = bench.Steps();
    const ui::TrackItemId hit = bench.Event(0);
    REQUIRE(bench.screen.Down(bench.At(1.5, Combat, 0.5f)));
    REQUIRE(bench.screen.MoveTo(bench.At(1.0, Combat, 0.5f)));
    REQUIRE(bench.screen.MoveTo(bench.At(0.5, Combat, 0.5f)));
    CHECK(bench.Lanes().IsDragging() && bench.Steps() == steps);
    REQUIRE(bench.screen.Up(bench.At(0.5, Combat, 0.5f)) && bench.Refresh());
    CHECK(bench.Steps() == steps + 1 && bench.Picks(hit));
    const double dropped = static_cast<double>(bench.Draft().Events().Events()[0].time);
    CHECK(math::Abs(dropped - 0.5) < 0.05);

    // 섹션을 함께 골랐으면 어느 것도 옮기지 않는다.
    REQUIRE(bench.Select(hit) && bench.Control(input::Key::Right));
    const double nudged = static_cast<double>(bench.Draft().Events().Events()[0].time);
    CHECK(nudged > dropped && nudged - dropped < 0.05 && bench.Steps() == steps + 2);
    REQUIRE(bench.Select(hit, bench.Section(1)) && bench.Control(input::Key::Right));
    CHECK(bench.Steps() == steps + 2);

    REQUIRE(bench.Lanes().DeleteSelected() && bench.Refresh());
    CHECK(bench.Draft().Events().Events().IsEmpty() && bench.Draft().Sections().Size() == 1);
    CHECK(bench.Steps() == steps + 3);
    REQUIRE(bench.Undo());
    CHECK(bench.Draft().Events().Events().Size() == 1 && bench.Draft().Sections().Size() == 2);
}

// F2는 마지막에 누른 이벤트 트랙의 이름을 고친다.
TEST(EditorAnimation_EventTracksRenameByKey) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Section(1)));
    AnimationTimelineRowCell* const cell = bench.view->Rows()->FindCell(Combat);
    REQUIRE(cell != nullptr);
    const ui::Geometry& geometry = cell->NameEditor()->GetGeometry();
    REQUIRE(bench.screen.Click(geometry.render.Apply({4.0f, geometry.size.y * 0.5f})));
    CHECK(bench.view->CanRenamePressedRow() && bench.commands->CanRun(GenericRenameCommand));
    bench.commands->Run(GenericRenameCommand, false);
    REQUIRE(bench.Refresh());
    CHECK(!bench.Menu().IsOpen());
    REQUIRE(cell->IsRenaming() && bench.Type("Hits"));
    CHECK(!cell->IsRenaming());
    CHECK(bench.Draft().Events().Tracks()[0] == bench.assets.N("Hits"));
    CHECK(bench.Draft().Sections()[1].name == bench.assets.N("Loop"));
}

} // namespace animation_event_tracks_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
