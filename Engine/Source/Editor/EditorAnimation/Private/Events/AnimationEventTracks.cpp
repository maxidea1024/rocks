#include "AnimationEventTracks.h"

#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineTimeText.h"
#include "AnimationEventEditing.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>

namespace rocks::editor {

namespace animation_event_tracks {

constexpr float RowHeight = 24.0f;

// 이보다 적게 옮긴 끝(초)은 그대로인 것으로 본다. 화면이 시작에 길이를 더해 끝을 구하므로 옮기지
// 않은 끝도 마지막 자리가 다를 수 있다.
constexpr double SameTime = 1.0e-9;

constexpr StringView MoveTitle = "Move Event";
constexpr StringView MoveManyTitle = "Move Events";
constexpr StringView TrimTitle = "Trim Event";
constexpr StringView RenameTitle = "Rename Event Track";

// 머리 줄을 찾는 글이다. 이벤트의 수는 찾지 않는다.
constexpr StringView HeaderFilterName = "Events";

constexpr ui::VectorImageKey ImmediateIcon =
    ui::VectorImageKey::FromPath("AnimationTimeline/Immediate");

constexpr TextLiteral HeaderText =
    Loc("AnimationEvents.Track.Header", "Events ({Count})",
        {.note = "Name of the timeline row above the event tracks. {Count} is the number of "
                 "events."});
constexpr TextLiteral MenuText =
    Loc("AnimationEvents.Track.Menu", "Track",
        {.note = "Button on an event row of the timeline. It opens the menu of the track."});
constexpr TextLiteral NoNameText =
    Loc("AnimationEvents.Track.NoName", "Enter a name for the track.");
constexpr TextLiteral BadNameText =
    Loc("AnimationEvents.Track.BadName", "This name cannot be used.");
constexpr TextLiteral NoneText =
    Loc("AnimationEvents.Event.None", "None",
        {.note = "Shown for an animation event that has neither a name nor a type."});
constexpr TextLiteral TypeText = Loc("AnimationEvents.Event.ToolTip.Type", "Type: {Type}");
constexpr TextLiteral TimeText = Loc("AnimationEvents.Event.ToolTip.Time", "Time: {Time}");
constexpr TextLiteral RangeText =
    Loc("AnimationEvents.Event.ToolTip.Range", "Start: {Start}, length: {Length}");
constexpr TextLiteral ImmediateText =
    Loc("AnimationEvents.Event.ToolTip.Immediate",
        "Immediate: runs at the exact time, before the rest of the frame is played.");
constexpr TextLiteral LineText = Invariant("{Text}\n{Line}");

Text AddLine(Text&& text, const Text& line) noexcept {
    return line.IsEmpty() ? Move(text) : LineText.Format({{"Text", text}, {"Line", line}});
}

// event가 보이는 트랙이다. 없는 트랙의 이벤트는 마지막 것이다. 트랙이 하나도 없으면 비어 있다.
Optional<uint32> ShownTrack(const AnimationEventDraft& draft, uint32 event) noexcept {
    const usize count = draft.Tracks().Size();
    if (count == 0 || event >= draft.Events().Size()) {
        return {};
    }

    const int32 track = draft.Events()[event].track;
    const bool exists = track >= 0 && static_cast<usize>(track) < count;
    return Optional<uint32>(static_cast<uint32>(exists ? static_cast<usize>(track) : count - 1));
}

} // namespace animation_event_tracks

AnimationEventTracks::AnimationEventTracks(AnimationEventEditing& editing) noexcept
    : editing_(editing), group_(editing.GetAllocator()) {
}

AnimationEventTracks::~AnimationEventTracks() noexcept = default;

void AnimationEventTracks::SetTimeDisplay(ui::TimeDisplay display) noexcept {
    revision_ += display != timeDisplay_ ? 1u : 0u;
    timeDisplay_ = display;
}

void AnimationEventTracks::SetRowMenu(AnimationEventRowMenu&& menu) noexcept {
    rowMenu_ = Move(menu);
    ++revision_;
}

// ---- 줄 ----

uint64 AnimationEventTracks::Revision() noexcept {
    const uint64 edited = editing_.Revision();
    const bool canEdit = editing_.CanEdit();
    const bool hasChanged = edited != editingRevision_ || canEdit != canEdit_;
    editingRevision_ = edited;
    canEdit_ = canEdit;
    if (hasChanged) {
        group_.Invalidate();
    }

    // 묶음이 열린 동안에는 짓지 않는다. 줄의 수가 바뀌면 화면이 되돌릴 줄을 잃는다.
    const auto passes =
        AnimationTimelineRowGroup::RowFilter::CreateLambda([this](uint32 row) noexcept {
            if (row == AnimationTimelineRowGroup::Header) {
                return group_.Matches(animation_event_tracks::HeaderFilterName);
            }

            const Text name = editing_.NameText(editing_.Draft().Tracks()[row]);
            return group_.Matches(name.SourcePattern());
        });
    const bool isBuilt =
        !editing_.IsEditing() &&
        group_.Update(static_cast<uint32>(editing_.Draft().Tracks().Size()), passes);
    revision_ += hasChanged || isBuilt ? 1u : 0u;
    return revision_;
}

Optional<uint32> AnimationEventTracks::TrackAt(usize lane) const noexcept {
    return group_.RowAt(lane);
}

Optional<usize> AnimationEventTracks::LaneOfTrack(uint32 track) const noexcept {
    return group_.LaneOf(track);
}

Text AnimationEventTracks::HeaderName() const noexcept {
    const int64 count = static_cast<int64>(editing_.Draft().Events().Size());
    return animation_event_tracks::HeaderText.Format({{"Count", count}});
}

AnimationTimelineRow AnimationEventTracks::RowAt(usize lane) const noexcept {
    using namespace animation_event_tracks;
    AnimationTimelineRow row;
    const Span<const Name> tracks = editing_.Draft().Tracks();
    if (lane >= group_.Count()) {
        return row;
    }

    if (rowMenu_.IsBound()) {
        row.menuLabel = Text(MenuText);
    }

    if (group_.IsHeader(lane)) {
        row.name = HeaderName();
        row.hasChildren = group_.HasArrow(static_cast<uint32>(tracks.Size()));
        row.isCollapsed = row.hasChildren && group_.IsCollapsed();
        return row;
    }

    const uint32 track = *group_.RowAt(lane);
    row.id = ToTrackItemId(AnimationTimelineItemKind::EventTrack, editing_.TrackNumber(track));
    row.depth = 1;
    row.canRename = canEdit_;
    if (track < tracks.Size()) {
        row.name = editing_.NameText(tracks[track]);
    }

    return row;
}

void AnimationEventTracks::SetCollapsed(usize lane, bool collapsed) noexcept {
    group_.SetCollapsed(lane, collapsed);
}

void AnimationEventTracks::ShowAllRows() noexcept {
    group_.ShowAll();
}

Result<void> AnimationEventTracks::SetFilter(StringView text) noexcept {
    return group_.SetFilter(text);
}

Result<void> AnimationEventTracks::FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept {
    if (lane >= group_.Count() || !rowMenu_.IsBound()) {
        return Result<void>::Success();
    }

    const Optional<uint32> track = TrackAt(lane);
    return rowMenu_.Execute(
        track ? Optional<uint32>(editing_.TrackNumber(*track)) : Optional<uint32>(), menu);
}

usize AnimationEventTracks::LaneCount() const noexcept {
    return group_.Count();
}

ui::TrackLane AnimationEventTracks::LaneAt(usize lane) const noexcept {
    ui::TrackLane shape;
    shape.height = animation_event_tracks::RowHeight;
    shape.readOnly = !canEdit_;
    shape.keyNames = TrackAt(lane).HasValue();
    // 같은 시간에 이벤트가 여럿 있을 수 있다.
    shape.keepOverlappedKeys = true;
    return shape;
}

Text AnimationEventTracks::RenameProblem(ui::TrackItemId row, StringView name) const noexcept {
    using namespace animation_event_tracks;
    (void)row;
    // 이름이 겹치는 트랙은 받는다. 트랙은 자리로 가리킨다.
    NamePool* const names = editing_.Names();
    const auto interned =
        names != nullptr ? names->TryIntern(name) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!interned) {
        return Text(BadNameText);
    }

    return interned.Value().IsNone() ? Text(NoNameText) : Text();
}

void AnimationEventTracks::RenameRow(ui::TrackItemId row, StringView name) noexcept {
    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    (void)editing_.Revision();
    NamePool* const names = editing_.Names();
    const Optional<uint32> track = KindOfTrackItem(row) == AnimationTimelineItemKind::EventTrack
                                       ? editing_.FindTrack(NumberOfTrackItem(row))
                                       : Optional<uint32>();
    const auto interned =
        names != nullptr ? names->TryIntern(name) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!track || !interned) {
        return;
    }

    // 실패는 editing_이 알린다. 그 알림이 창을 닫을 수 있으므로 뒤에서 아무것도 하지 않는다.
    (void)editing_.Edit(animation_event_tracks::RenameTitle,
                        AnimationEventEdit::CreateLambda([track = *track, value = interned.Value()](
                                                             AnimationEventDraft& draft) noexcept {
                            return draft.RenameTrack(track, value);
                        }));
}

// ---- 항목 ----

Text AnimationEventTracks::TimeText(double seconds) const noexcept {
    return AnimationTimelineTimeText(editing_.GetAllocator(), seconds, timeDisplay_,
                                     editing_.TimelineRate());
}

Text AnimationEventTracks::EventToolTip(uint32 event, const Text& name) const noexcept {
    using namespace animation_event_tracks;
    const ClipEvent& value = editing_.Draft().Events()[event];
    const Interval<double> time = editing_.ShownTime(event);
    Text text = name.Clone();
    // 이름이 없어 종류를 이름으로 보였으면 다시 적지 않는다.
    if (!value.name.IsNone() && !value.type.IsNone()) {
        text = AddLine(Move(text), TypeText.Format({{"Type", editing_.NameText(value.type)}}));
    }

    text = AddLine(Move(text),
                   value.duration > 0.0f
                       ? RangeText.Format({{"Start", TimeText(time.min)},
                                           {"Length", TimeText(time.max - time.min)}})
                       : animation_event_tracks::TimeText.Format({{"Time", TimeText(time.min)}}));
    if (value.immediate) {
        text = AddLine(Move(text), Text(ImmediateText));
    }

    return AddLine(Move(text), editing_.IssueText(event));
}

ui::TrackItem AnimationEventTracks::EventItem(uint32 event) const noexcept {
    using namespace animation_event_tracks;
    const ClipEvent& value = editing_.Draft().Events()[event];
    const Interval<double> time = editing_.ShownTime(event);
    ui::TrackItem item;
    item.id = ToTrackItemId(AnimationTimelineItemKind::Event, editing_.EventNumber(event));
    item.kind = value.duration > 0.0f ? ui::TrackItemKind::Bar : ui::TrackItemKind::Key;
    item.start = time.min;
    item.end = time.max;
    item.color = ui::ColorRef::FromTheme(ui::ThemeSlot::AccentPurple);
    item.name = editing_.NameText(!value.name.IsNone() ? value.name : value.type);
    if (item.name.IsEmpty()) {
        item.name = Text(NoneText);
    }

    if (Text issue = editing_.IssueText(event); !issue.IsEmpty()) {
        item.icon = ui::icons::Error;
        item.iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Error);
        item.iconToolTip = Move(issue);
    } else if (value.immediate) {
        item.icon = ImmediateIcon;
        item.iconToolTip = Text(ImmediateText);
    }

    item.toolTip = EventToolTip(event, item.name);
    return item;
}

Result<void> AnimationEventTracks::ReadItems(usize lane, const Interval<double>& time,
                                             Array<ui::TrackItem>& out) noexcept {
    const Optional<uint32> track = TrackAt(lane);
    const AnimationEventDraft& draft = editing_.Draft();
    for (uint32 event = 0; track && event < draft.Events().Size(); ++event) {
        const Interval<double> shown = editing_.ShownTime(event);
        if (!(animation_event_tracks::ShownTrack(draft, event) == track) || shown.min > time.max ||
            shown.max < time.min) {
            continue;
        }

        if (auto added = out.TryPushBack(EventItem(event)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<usize> AnimationEventTracks::FindItem(ui::TrackItemId id, ui::TrackItem& out) noexcept {
    const Optional<uint32> event = KindOfTrackItem(id) == AnimationTimelineItemKind::Event
                                       ? editing_.FindEvent(NumberOfTrackItem(id))
                                       : Optional<uint32>();
    const Optional<uint32> track =
        event ? animation_event_tracks::ShownTrack(editing_.Draft(), *event) : Optional<uint32>();
    const Optional<usize> lane = track ? LaneOfTrack(*track) : Optional<usize>();
    if (!lane) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    out = EventItem(*event);
    return Result<usize>::Success(*lane);
}

// ---- 끌기 ----

void AnimationEventTracks::SetEditing(bool isEditing) noexcept {
    isOpen_ = isEditing;
    if (!isEditing) {
        // 누른 이벤트는 묶음을 열기 전에 ReadSnapTimes로 받는다.
        pressed_ = ui::TrackItemId::None;
    }
}

bool AnimationEventTracks::CanMove(ui::TrackItemId pressed, ui::TrackItemId item,
                                   ui::TrackItemPart part) noexcept {
    const Optional<uint32> event = KindOfTrackItem(item) == AnimationTimelineItemKind::Event
                                       ? editing_.FindEvent(NumberOfTrackItem(item))
                                       : Optional<uint32>();
    if (!event) {
        return false;
    }

    if (part == ui::TrackItemPart::Body || part == ui::TrackItemPart::Icon) {
        return pressed == ui::TrackItemId::None ||
               KindOfTrackItem(pressed) == AnimationTimelineItemKind::Event;
    }

    // 끝을 끄는 것은 누른 구간 하나다.
    return item == pressed && editing_.Draft().Events()[*event].duration > 0.0f;
}

bool AnimationEventTracks::CanMoveToLane(ui::TrackItemId item, usize lane) noexcept {
    return KindOfTrackItem(item) == AnimationTimelineItemKind::Event && TrackAt(lane).HasValue();
}

Result<void> AnimationEventTracks::ReadSnapTimes(ui::TrackItemId pressed,
                                                 Array<ui::TrackSnapTime>& out) noexcept {
    pressed_ = pressed;
    const usize count = snaps_ ? editing_.Draft().Events().Size() : 0;
    for (uint32 event = 0; event < count; ++event) {
        const Interval<double> time = editing_.ShownTime(event);
        const ui::TrackItemId id =
            ToTrackItemId(AnimationTimelineItemKind::Event, editing_.EventNumber(event));
        auto added = out.TryPushBack({time.min, id});
        added = added && time.max > time.min ? out.TryPushBack({time.max, id}) : Move(added);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationEventTracks::MoveItems(Span<const ui::TrackItemPlace> places,
                                             ui::EditChange change) noexcept {
    using namespace animation_event_tracks;
    // 끄는 동안에도 놓을 때의 자리 그대로다.
    (void)change;
    if (!isOpen_ || !editing_.CanEdit()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (places.IsEmpty()) {
        return Result<void>::Success();
    }

    const AnimationEventDraft& stored = editing_.Stored();
    Array<AnimationEventMove> moves(editing_.GetAllocator());
    // 화면은 항목마다 따로 프레임에 맞춘다. 누른 것의 이동량 하나를 모두에 써야 간격이 남는다.
    usize lead = 0;
    bool changesTrack = false;
    for (usize index = 0; index < places.Size(); ++index) {
        const ui::TrackItemPlace& place = places[index];
        const Optional<uint32> track = TrackAt(place.lane);
        if (!math::IsFinite(place.start) || !math::IsFinite(place.end) || place.end < place.start ||
            !track) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Optional<uint32> event = KindOfTrackItem(place.id) == AnimationTimelineItemKind::Event
                                           ? editing_.FindStoredEvent(NumberOfTrackItem(place.id))
                                           : Optional<uint32>();
        if (!event) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        lead = place.id == pressed_ ? index : lead;
        changesTrack = changesTrack || !(ShownTrack(stored, *event) == track);
        if (auto added = moves.TryPushBack({.event = *event, .track = static_cast<int32>(*track)});
            !added) {
            return added;
        }
    }

    const uint32 event = moves[lead].event;
    const double start = static_cast<double>(stored.Events()[event].time);
    const double length = static_cast<double>(stored.Events()[event].duration);
    const double startOffset = places[lead].start - start;
    const double endOffset = places[lead].end - (start + length);
    const bool startMoved = math::Abs(startOffset) > SameTime;
    const bool endMoved = math::Abs(endOffset) > SameTime;
    if (moves.Size() == 1 && !changesTrack && length > 0.0 && startMoved != endMoved) {
        return TrimEvent(event, startMoved ? startOffset : 0.0, endMoved ? endOffset : 0.0);
    }

    if (!startMoved && !changesTrack) {
        // 제자리면 처음 값과 비트까지 같아야 한다.
        return editing_.Preview(moves.Size() > 1 ? MoveManyTitle : MoveTitle, {});
    }

    return MoveEvents(moves.View(), startMoved ? startOffset : 0.0);
}

Result<void> AnimationEventTracks::MoveEvents(Span<const AnimationEventMove> moves,
                                              double offset) noexcept {
    using namespace animation_event_tracks;
    const double length = editing_.Length();
    return editing_.Preview(moves.Size() > 1 ? MoveManyTitle : MoveTitle,
                            AnimationEventEdit::CreateLambda(
                                [moves, offset, length](AnimationEventDraft& draft) noexcept {
                                    return draft.MoveEvents(moves, offset, length);
                                }));
}

Result<void> AnimationEventTracks::TrimEvent(uint32 event, double startOffset,
                                             double endOffset) noexcept {
    const bool isStart = startOffset != 0.0;
    const AnimationEventEdge edge = isStart ? AnimationEventEdge::Start : AnimationEventEdge::End;
    const double offset = isStart ? startOffset : endOffset;
    const AnimationEventLimits limits{.length = editing_.Length(),
                                      .frame = 1.0 / editing_.TimelineRate().AsDecimal()};
    return editing_.Preview(animation_event_tracks::TrimTitle,
                            AnimationEventEdit::CreateLambda(
                                [event, edge, offset, limits](AnimationEventDraft& draft) noexcept {
                                    return draft.TrimEvent(event, edge, offset, limits);
                                }));
}

Result<void> AnimationEventTracks::RemoveItems(Span<const ui::TrackItemId> items) noexcept {
    // 다른 소스의 것과 함께 지우도록 줄을 잇는 쪽이 한다.
    return items.IsEmpty() ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::editor
