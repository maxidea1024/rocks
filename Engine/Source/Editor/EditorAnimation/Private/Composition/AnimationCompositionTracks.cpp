#include "AnimationCompositionTracks.h"

#include "../Timeline/AnimationTimelineTimeText.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"

#include <Base/InitializerList.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>

// 줄과 항목을 만드는 곳이다. 끌기와 지우기는 AnimationCompositionTracksEdit.cpp에 있다.
namespace rocks::editor {

namespace animation_composition_tracks {

constexpr float HeaderHeight = 24.0f;
constexpr float SlotHeight = 48.0f;
// 이어진 막대를 번갈아 놓는 단의 수다.
constexpr uint8 SlotTiers = 2;

constexpr ui::VectorImageKey LoopIcon = ui::VectorImageKey::FromPath("AnimationPreview/Loop");

constexpr TextLiteral HeaderText = Loc("AnimationCompositionEditor.Track.Header", "Composition");
constexpr TextLiteral HeaderGroupText =
    Loc("AnimationCompositionEditor.Track.HeaderWithGroup", "Composition ({Group})",
        {.note = "Name of the timeline row with the sections. {Group} is a slot group."});
constexpr TextLiteral HeaderToolTip =
    Loc("AnimationCompositionEditor.Track.HeaderToolTip",
        "This composition uses the group ''{Group}''. The group is set by the first slot.");
constexpr TextLiteral ChildHeaderText =
    Loc("AnimationCompositionEditor.Track.ChildHeader", "Child Composition");
constexpr TextLiteral ChildHeaderGroupText =
    Loc("AnimationCompositionEditor.Track.ChildHeaderWithGroup", "Child Composition ({Group})",
        {.note = "Name of the timeline row with the sections, for a composition that takes its "
                 "layout from a parent. {Group} is a slot group."});
constexpr TextLiteral ChildHeaderToolTip =
    Loc("AnimationCompositionEditor.Track.ChildHeaderToolTip",
        "This composition takes its layout from its parent. Only the animations can be replaced "
        "here. Edit the parent to change the layout.");
constexpr TextLiteral SlotText = Invariant("{Group}.{Slot}");
constexpr TextLiteral SlotMenuText =
    Loc("AnimationCompositionEditor.Track.SlotMenu", "Slot",
        {.note = "Button on a slot row of the timeline. It opens the menu of the slot."});
constexpr TextLiteral NoSlotText = Loc("AnimationCompositionEditor.Track.NoSlot", "No Slot");
constexpr TextLiteral NoClipText =
    Loc("AnimationCompositionEditor.Segment.NoAnimation", "No Animation");
constexpr TextLiteral RateSuffixText = Invariant("{Name} \xC3\x97{Rate}");
constexpr TextLiteral LoopSuffixText = Invariant("{Name} \xE2\x86\xBB{Count}");
constexpr TextLiteral SegmentToolTipText =
    Loc("AnimationCompositionEditor.Segment.ToolTip",
        "{Name}\nStart: {Start}, length: {Length}\nAnimation range: {From} \xE2\x80\x93 {To}",
        {.note = "Tooltip of a segment: where it is on the timeline, and the part of the "
                 "animation it plays."});
constexpr TextLiteral SubstitutedText =
    Loc("AnimationCompositionEditor.Segment.Substituted", "Replaces {Name} of the parent.",
        {.note = "Tooltip of a segment of a child composition. {Name} is an animation."});
constexpr TextLiteral SectionToolTipText =
    Loc("AnimationCompositionEditor.Section.ToolTip", "{Name}\nTime: {Time}");
constexpr TextLiteral NextSectionText =
    Loc("AnimationCompositionEditor.Section.Next", "Next section: {Name}");
constexpr TextLiteral LoopsText =
    Loc("AnimationCompositionEditor.Section.Loops", "This section repeats itself.");
constexpr TextLiteral NoteText = Invariant("{Text}\n{Note}");

ui::ColorRef ColorOf(AnimationCompositionSegmentState state) noexcept {
    switch (state) {
    case AnimationCompositionSegmentState::Ready:
        return ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGreen);
    case AnimationCompositionSegmentState::TooLong:
        return ui::ColorRef::FromTheme(ui::ThemeSlot::AccentOrange);
    case AnimationCompositionSegmentState::Broken:
        break;
    }

    return ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGray);
}

Text HeaderName(bool isChild, const Text& group) noexcept {
    if (group.IsEmpty()) {
        return Text(isChild ? ChildHeaderText : HeaderText);
    }

    return (isChild ? ChildHeaderGroupText : HeaderGroupText).Format({{"Group", group}});
}

} // namespace animation_composition_tracks

AnimationCompositionTracks::AnimationCompositionTracks(AnimationCompositionEdits& edits) noexcept
    : edits_(edits), group_(edits.GetAllocator()), moving_(edits.GetAllocator()) {
}

AnimationCompositionTracks::~AnimationCompositionTracks() noexcept = default;

Allocator& AnimationCompositionTracks::GetAllocator() const noexcept {
    return edits_.GetAllocator();
}

void AnimationCompositionTracks::SetTimeDisplay(ui::TimeDisplay display) noexcept {
    revision_ += display != timeDisplay_ ? 1u : 0u;
    timeDisplay_ = display;
}

void AnimationCompositionTracks::SetTimingNumbers(
    AnimationTimelineTimingNumber&& numbers) noexcept {
    timingNumbers_ = Move(numbers);
    ++revision_;
}

void AnimationCompositionTracks::SetRowMenu(AnimationCompositionRowMenu&& menu) noexcept {
    rowMenu_ = Move(menu);
    ++revision_;
}

// ---- 줄 ----

uint64 AnimationCompositionTracks::Revision() noexcept {
    const uint64 edited = edits_.Revision();
    const bool canEdit = edits_.CanEdit();
    const bool hasChanged = edited != editsRevision_ || canEdit != canEdit_;
    editsRevision_ = edited;
    canEdit_ = canEdit;
    if (hasChanged) {
        group_.Invalidate();
    }

    // 묶음이 열린 동안에는 짓지 않는다. 줄의 수가 바뀌면 화면이 되돌릴 줄을 잃는다.
    const auto passes =
        AnimationTimelineRowGroup::RowFilter::CreateLambda([this](uint32 row) noexcept {
            return row == AnimationTimelineRowGroup::Header ? HeaderPassesFilter()
                                                            : PassesFilter(row);
        });
    const bool isBuilt = !edits_.IsEditing() && group_.Update(edits_.Draft().TrackCount(), passes);
    revision_ += hasChanged || isBuilt ? 1u : 0u;
    return revision_;
}

Text AnimationCompositionTracks::GroupName() const noexcept {
    return edits_.SlotGroupName(edits_.Draft().TrackSlot(0));
}

bool AnimationCompositionTracks::PassesFilter(uint32 track) const noexcept {
    const Name slot = edits_.Draft().TrackSlot(track);
    const Text group = edits_.SlotGroupName(slot);
    Text name = edits_.NameText(slot);
    if (name.IsEmpty()) {
        name = Text(animation_composition_tracks::NoSlotText);
    }

    // 보이는 이름과 같게 잇는다.
    StringBuilder<> shown(GetAllocator());
    shown.Append(group.SourcePattern());
    shown.Append(group.IsEmpty() ? StringView() : StringView("."));
    shown.Append(name.SourcePattern());
    return group_.Matches(shown.View());
}

bool AnimationCompositionTracks::HeaderPassesFilter() const noexcept {
    using namespace animation_composition_tracks;
    const Text group = GroupName();
    // 보이는 이름과 같게 잇는다.
    StringBuilder<> shown(GetAllocator());
    shown.Append(HeaderName(edits_.IsChild(), {}).SourcePattern());
    if (!group.IsEmpty()) {
        shown.Append(" (");
        shown.Append(group.SourcePattern());
        shown.Append(")");
    }

    return group_.Matches(shown.View());
}

Optional<uint32> AnimationCompositionTracks::TrackAt(usize lane) const noexcept {
    return group_.RowAt(lane);
}

Optional<usize> AnimationCompositionTracks::LaneOfTrack(uint32 track) const noexcept {
    return group_.LaneOf(track);
}

Optional<usize> AnimationCompositionTracks::HeaderLane() const noexcept {
    return group_.HeaderLane();
}

AnimationTimelineRow AnimationCompositionTracks::RowAt(usize lane) const noexcept {
    using namespace animation_composition_tracks;
    AnimationTimelineRow row;
    if (lane >= group_.Count()) {
        return row;
    }

    if (group_.IsHeader(lane)) {
        const Text group = GroupName();
        row.name = HeaderName(edits_.IsChild(), group);
        if (edits_.IsChild()) {
            row.toolTip = Text(ChildHeaderToolTip);
        } else if (!group.IsEmpty()) {
            row.toolTip = HeaderToolTip.Format({{"Group", group}});
        }

        row.hasChildren = group_.HasArrow(edits_.Draft().TrackCount());
        row.isCollapsed = row.hasChildren && group_.IsCollapsed();
        return row;
    }

    const uint32 track = *group_.RowAt(lane);
    const Name slot = edits_.Draft().TrackSlot(track);
    const Text group = edits_.SlotGroupName(slot);
    Text name = edits_.NameText(slot);
    if (name.IsEmpty()) {
        name = Text(NoSlotText);
    }

    row.id = ToTrackItemId(AnimationTimelineItemKind::Track, edits_.TrackNumber(track));
    row.depth = 1;
    row.name = group.IsEmpty() ? Move(name) : SlotText.Format({{"Group", group}, {"Slot", name}});
    row.toolTip = row.name.Clone();
    if (rowMenu_.IsBound()) {
        row.menuLabel = Text(SlotMenuText);
    }

    if (const AnimationCompositionDiagnostic* const issue = edits_.FindTrackIssue(track);
        issue != nullptr) {
        row.icon = ui::icons::Error;
        row.iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Error);
        row.iconToolTip = AnimationCompositionIssueText(*issue);
    } else if (edits_.IsShortTrack(track)) {
        row.icon = ui::icons::Warning;
        row.iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Warning);
        row.iconToolTip = AnimationCompositionShortTrackText();
    }

    return row;
}

void AnimationCompositionTracks::SetCollapsed(usize lane, bool collapsed) noexcept {
    group_.SetCollapsed(lane, collapsed);
}

Result<void> AnimationCompositionTracks::SetFilter(StringView text) noexcept {
    return group_.SetFilter(text);
}

void AnimationCompositionTracks::ShowAllRows() noexcept {
    group_.ShowAll();
}

Result<void> AnimationCompositionTracks::FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept {
    const Optional<uint32> track = TrackAt(lane);
    return track && rowMenu_.IsBound() ? rowMenu_.Execute(edits_.TrackNumber(*track), menu)
                                       : Result<void>::Success();
}

usize AnimationCompositionTracks::LaneCount() const noexcept {
    return group_.Count();
}

ui::TrackLane AnimationCompositionTracks::LaneAt(usize lane) const noexcept {
    using namespace animation_composition_tracks;
    ui::TrackLane shape;
    shape.readOnly = !canEdit_;
    if (TrackAt(lane)) {
        shape.height = SlotHeight;
        shape.tiers = SlotTiers;
    } else {
        shape.height = HeaderHeight;
        shape.hasMarkers = true;
    }

    return shape;
}

// ---- 항목 ----

Text AnimationCompositionTracks::TimeText(double seconds) const noexcept {
    return AnimationTimelineTimeText(GetAllocator(), seconds, timeDisplay_, edits_.TimelineRate());
}

AnimationCompositionTracks::Place
AnimationCompositionTracks::SegmentPlace(uint32 track, uint32 segment) const noexcept {
    const AnimationCompositionDraft& draft = edits_.Draft();
    const AnimationCompositionDraft& stored = edits_.Stored();
    const double start = draft.SegmentStart(track, segment);
    const double length = draft.SegmentLength(track, segment);
    if (follow_ == Follow::None) {
        return {start, start + length};
    }

    const uint32 number = edits_.SegmentNumber(track, segment);
    const ui::TrackItemId id = ToTrackItemId(AnimationTimelineItemKind::Segment, number);
    const bool isMoving = moving_.Contains(id);
    if (follow_ == Follow::Move) {
        const auto from = isMoving ? edits_.FindStoredSegment(number)
                                   : Optional<AnimationCompositionSegmentIndex>();
        if (!from) {
            return {start, start + length};
        }

        const double first = stored.SegmentStart(from->track, from->segment);
        return {first + followOffset_,
                first + stored.SegmentLength(from->track, from->segment) + followOffset_};
    }

    // 자르기는 순서를 바꾸지 않으므로 자리가 처음과 같다.
    const double first = stored.SegmentStart(track, segment);
    const double last = first + stored.SegmentLength(track, segment);
    // 자른 것이 없으면 계산 오차 없이 처음 자리다. 화면이 옮겼는지를 이 값으로 안다.
    return isMoving && length != stored.SegmentLength(track, segment) ? Place{last - length, last}
                                                                      : Place{first, last};
}

double AnimationCompositionTracks::SectionTime(uint32 section) const noexcept {
    const AnimationCompositionDraft& draft = edits_.TimeDraft();
    return section < draft.Sections().Size() ? draft.Sections()[section].startTime : 0.0;
}

Text AnimationCompositionTracks::SegmentToolTip(uint32 track, uint32 segment, const Text& name,
                                                const Text& note) const noexcept {
    using namespace animation_composition_tracks;
    const AnimationCompositionSegment& value = *edits_.Draft().FindSegmentValue(track, segment);
    const Place place = SegmentPlace(track, segment);
    Text text = SegmentToolTipText.Format({{"Name", name},
                                           {"Start", TimeText(place.start)},
                                           {"Length", TimeText(place.end - place.start)},
                                           {"From", TimeText(value.clipStartTime)},
                                           {"To", TimeText(value.clipEndTime)}});
    return note.IsEmpty() ? Move(text) : NoteText.Format({{"Text", text}, {"Note", note}});
}

ui::TrackItem AnimationCompositionTracks::SegmentItem(uint32 track, uint32 segment) const noexcept {
    using namespace animation_composition_tracks;
    ui::TrackItem item;
    const AnimationCompositionSegment* const value =
        edits_.Draft().FindSegmentValue(track, segment);
    if (value == nullptr) {
        return item;
    }

    const Place place = SegmentPlace(track, segment);
    item.id =
        ToTrackItemId(AnimationTimelineItemKind::Segment, edits_.SegmentNumber(track, segment));
    item.kind = ui::TrackItemKind::Bar;
    item.start = place.start;
    item.end = place.end;
    const AnimationCompositionSegmentState state = edits_.SegmentState(track, segment);
    const bool isSubstituted = edits_.IsSubstituted(track, segment);
    // 부모와 다른 클립을 한눈에 가린다. 문제의 색이 먼저다.
    item.color = isSubstituted && state == AnimationCompositionSegmentState::Ready
                     ? ui::ColorRef::FromTheme(ui::ThemeSlot::AccentPurple)
                     : ColorOf(state);
    item.tier = static_cast<uint8>(segment % SlotTiers);
    item.name = edits_.SegmentName(track, segment);
    if (item.name.IsEmpty()) {
        item.name = Text(NoClipText);
    }

    if (value->playRate != 1.0f) {
        item.name = RateSuffixText.Format({{"Name", item.name}, {"Rate", value->playRate}});
    }

    if (value->loopCount != 1) {
        item.name = LoopSuffixText.Format({{"Name", item.name}, {"Count", value->loopCount}});
    }

    Text note;
    if (const AnimationCompositionDiagnostic* const issue = edits_.FindSegmentIssue(track, segment);
        issue != nullptr) {
        note = AnimationCompositionIssueText(*issue);
        item.icon = ui::icons::Error;
        item.iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Error);
        item.iconToolTip = note.Clone();
    } else if (isSubstituted) {
        note =
            SubstitutedText.Format({{"Name", edits_.ClipName(edits_.ParentClip(track, segment))}});
    }

    item.toolTip = SegmentToolTip(track, segment, item.name, note);
    return item;
}

ui::TrackItem AnimationCompositionTracks::SectionItem(uint32 section) const noexcept {
    using namespace animation_composition_tracks;
    ui::TrackItem item;
    const Span<const AnimationCompositionSection> sections = edits_.Draft().Sections();
    if (section >= sections.Size()) {
        return item;
    }

    const AnimationCompositionSection& value = sections[section];
    item.id = ToTrackItemId(AnimationTimelineItemKind::Section, edits_.SectionNumber(section));
    item.kind = ui::TrackItemKind::Marker;
    item.start = SectionTime(section);
    item.end = item.start;
    item.color = ui::ColorRef::FromTheme(ui::ThemeSlot::AccentBlue);
    item.name = edits_.NameText(value.name);
    Text note;
    if (const AnimationCompositionDiagnostic* const issue = edits_.FindSectionIssue(section);
        issue != nullptr) {
        note = AnimationCompositionIssueText(*issue);
        item.icon = ui::icons::Error;
        item.iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Error);
    } else if (!value.nextSection.IsNone()) {
        for (uint32 next = 0; next < sections.Size(); ++next) {
            if (!(sections[next].name == value.nextSection)) {
                continue;
            }

            const bool isLater = SectionTime(next) > item.start;
            item.icon = next == section ? LoopIcon
                        : isLater       ? ui::icons::ChevronRight
                                        : ui::icons::ChevronLeft;
            note = next == section
                       ? Text(LoopsText)
                       : NextSectionText.Format({{"Name", edits_.NameText(value.nextSection)}});
            break;
        }
    }

    item.iconToolTip = note.Clone();
    Text text = SectionToolTipText.Format({{"Name", item.name}, {"Time", TimeText(item.start)}});
    item.toolTip = note.IsEmpty() ? Move(text) : NoteText.Format({{"Text", text}, {"Note", note}});
    if (timingNumbers_.IsBound()) {
        item.name = AnimationTimelineNumberedName(
            Move(item.name), timingNumbers_.Execute(NumberOfTrackItem(item.id)));
    }

    return item;
}

Result<void> AnimationCompositionTracks::ReadItems(usize lane, const Interval<double>& time,
                                                   Array<ui::TrackItem>& out) noexcept {
    if (lane >= group_.Count()) {
        return Result<void>::Success();
    }

    const Optional<uint32> track = TrackAt(lane);
    if (!track) {
        const usize count = edits_.Draft().Sections().Size();
        for (uint32 section = 0; section < count; ++section) {
            if (!time.Contains(SectionTime(section))) {
                continue;
            }

            if (auto added = out.TryPushBack(SectionItem(section)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 끄는 막대는 다른 막대의 위에 그린다.
    for (const bool isMovingTurn : {false, true}) {
        for (uint32 segment = 0; segment < edits_.Draft().SegmentCount(*track); ++segment) {
            const ui::TrackItemId id = ToTrackItemId(AnimationTimelineItemKind::Segment,
                                                     edits_.SegmentNumber(*track, segment));
            const Place place = SegmentPlace(*track, segment);
            if (moving_.Contains(id) != isMovingTurn || place.start > time.max ||
                place.end < time.min) {
                continue;
            }

            if (auto added = out.TryPushBack(SegmentItem(*track, segment)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<usize> AnimationCompositionTracks::FindItem(ui::TrackItemId id,
                                                   ui::TrackItem& out) noexcept {
    const uint32 number = NumberOfTrackItem(id);
    Optional<usize> lane;
    if (KindOfTrackItem(id) == AnimationTimelineItemKind::Section) {
        if (const auto section = edits_.FindSection(number); section) {
            lane = HeaderLane();
            out = SectionItem(*section);
        }
    } else if (KindOfTrackItem(id) == AnimationTimelineItemKind::Segment) {
        if (const auto segment = edits_.FindSegment(number); segment) {
            lane = LaneOfTrack(segment->track);
            out = SegmentItem(segment->track, segment->segment);
        }
    }

    return lane ? Result<usize>::Success(*lane) : Result<usize>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::editor
