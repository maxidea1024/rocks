#include "AnimationCompositionTracks.h"

#include "../EditorAnimationLog.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/TimeFormat.h>
#include <UiCore/Styles/CoreIcons.h>

// 줄과 항목을 만드는 곳이다. 끌기와 지우기는 AnimationCompositionTracksEdit.cpp에 있다.
namespace rocks::editor {

namespace animation_composition_tracks {

constexpr float HeaderHeight = 24.0f;
constexpr float SlotHeight = 48.0f;
// 이어진 막대를 번갈아 놓는 단의 수다.
constexpr uint8 SlotTiers = 2;

// rows_에서 머리 줄이다.
constexpr uint32 HeaderRow = AnimationCompositionDraft::NoId;

// 툴팁의 초를 보일 때 구별하는 가장 짧은 시간이다.
constexpr double ToolTipResolution = 0.01;

constexpr ui::VectorImageKey LoopIcon = ui::VectorImageKey::FromPath("AnimationPreview/Loop");

constexpr TextLiteral HeaderText = Loc("AnimationCompositionEditor.Track.Header", "Composition");
constexpr TextLiteral HeaderGroupText =
    Loc("AnimationCompositionEditor.Track.HeaderWithGroup", "Composition ({Group})",
        {.note = "Name of the timeline row with the sections. {Group} is a slot group."});
constexpr TextLiteral HeaderToolTip =
    Loc("AnimationCompositionEditor.Track.HeaderToolTip",
        "This composition uses the group ''{Group}''. The group is set by the first slot.");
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

} // namespace animation_composition_tracks

AnimationCompositionTracks::AnimationCompositionTracks(AnimationCompositionEdits& edits) noexcept
    : edits_(edits), rows_(edits.GetAllocator()), filter_(edits.GetAllocator()),
      moving_(edits.GetAllocator()) {
}

AnimationCompositionTracks::~AnimationCompositionTracks() noexcept = default;

Allocator& AnimationCompositionTracks::GetAllocator() const noexcept {
    return edits_.GetAllocator();
}

void AnimationCompositionTracks::SetTimeDisplay(ui::TimeDisplay display) noexcept {
    revision_ += display != timeDisplay_ ? 1u : 0u;
    timeDisplay_ = display;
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
    needsRows_ = needsRows_ || hasChanged;
    bool isBuilt = false;
    // 묶음이 열린 동안 줄의 수가 바뀌면 화면이 되돌릴 줄을 잃는다.
    if (needsRows_ && !edits_.IsEditing()) {
        const auto built = BuildRows();
        isBuilt = built.IsOk();
        needsRows_ = !isBuilt;
        if (!isBuilt) {
            // 다음 프레임에 다시 만든다.
            rows_.Clear();
            Log::Warning(LogEditorAnimation, "The timeline rows could not be built: {Error}",
                         ErrorCodeName(built.Error()));
        }
    }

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
    return shown.View().Contains(filter_.View());
}

bool AnimationCompositionTracks::HeaderPassesFilter() const noexcept {
    using namespace animation_composition_tracks;
    const Text group = GroupName();
    // 보이는 이름과 같게 잇는다.
    StringBuilder<> shown(GetAllocator());
    shown.Append(Text(HeaderText).SourcePattern());
    if (!group.IsEmpty()) {
        shown.Append(" (");
        shown.Append(group.SourcePattern());
        shown.Append(")");
    }

    return shown.View().Contains(filter_.View());
}

Result<void> AnimationCompositionTracks::BuildRows() noexcept {
    using namespace animation_composition_tracks;
    rows_.Clear();
    auto done = rows_.TryPushBack(HeaderRow);
    const bool isFiltering = !filter_.IsEmpty();
    const uint32 count = isCollapsed_ && !isFiltering ? 0u : edits_.Draft().TrackCount();
    for (uint32 track = 0; done && track < count; ++track) {
        if (!isFiltering || PassesFilter(track)) {
            done = rows_.TryPushBack(track);
        }
    }

    // 맞는 줄이 있으면 그 머리 줄은 남는다.
    if (done && isFiltering && rows_.Size() == 1 && !HeaderPassesFilter()) {
        rows_.Clear();
    }

    return done;
}

Optional<uint32> AnimationCompositionTracks::TrackAt(usize lane) const noexcept {
    return lane < rows_.Size() && rows_[lane] != animation_composition_tracks::HeaderRow
               ? Optional<uint32>(rows_[lane])
               : Optional<uint32>();
}

Optional<usize> AnimationCompositionTracks::LaneOfTrack(uint32 track) const noexcept {
    for (usize lane = 0; lane < rows_.Size(); ++lane) {
        if (rows_[lane] == track && track != animation_composition_tracks::HeaderRow) {
            return Optional<usize>(lane);
        }
    }

    return {};
}

Optional<usize> AnimationCompositionTracks::HeaderLane() const noexcept {
    return !rows_.IsEmpty() ? Optional<usize>(usize{0}) : Optional<usize>();
}

AnimationTimelineRow AnimationCompositionTracks::RowAt(usize lane) const noexcept {
    using namespace animation_composition_tracks;
    AnimationTimelineRow row;
    if (lane >= rows_.Size()) {
        return row;
    }

    const uint32 track = rows_[lane];
    if (track == HeaderRow) {
        Text group = GroupName();
        if (group.IsEmpty()) {
            row.name = Text(HeaderText);
        } else {
            row.name = HeaderGroupText.Format({{"Group", group}});
            row.toolTip = HeaderToolTip.Format({{"Group", group}});
        }

        // 거르는 동안에는 접은 것도 펼쳐 보이므로 화살표가 없다.
        row.hasChildren = filter_.IsEmpty() && edits_.Draft().TrackCount() > 0;
        row.isCollapsed = row.hasChildren && isCollapsed_;
        return row;
    }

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
    // 거르는 동안에는 접는 화살표가 없다.
    if (lane < rows_.Size() && rows_[lane] == animation_composition_tracks::HeaderRow &&
        filter_.IsEmpty() && isCollapsed_ != collapsed) {
        isCollapsed_ = collapsed;
        needsRows_ = true;
    }
}

Result<void> AnimationCompositionTracks::SetFilter(StringView text) noexcept {
    if (text == filter_.View()) {
        return Result<void>::Success();
    }

    auto assigned = filter_.TryAssign(text);
    needsRows_ = needsRows_ || assigned.IsOk();
    return assigned;
}

void AnimationCompositionTracks::ShowAllRows() noexcept {
    needsRows_ = needsRows_ || isCollapsed_ || !filter_.IsEmpty();
    filter_.Clear();
    isCollapsed_ = false;
}

Result<void> AnimationCompositionTracks::FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept {
    const Optional<uint32> track = TrackAt(lane);
    return track && rowMenu_.IsBound() ? rowMenu_.Execute(edits_.TrackNumber(*track), menu)
                                       : Result<void>::Success();
}

usize AnimationCompositionTracks::LaneCount() const noexcept {
    return rows_.Size();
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
    String text(GetAllocator());
    const ui::TimeFormat format{.display = timeDisplay_, .rate = edits_.TimelineRate()};
    // 문제가 있는 세그먼트의 시간은 유한하지 않을 수 있다. 그때는 빈 글이고 까닭이 따로 보인다.
    (void)ui::FormatTime(format, seconds, animation_composition_tracks::ToolTipResolution, text);
    return Text::FromValue(text.View());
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
    item.color = ColorOf(edits_.SegmentState(track, segment));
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
    return item;
}

Result<void> AnimationCompositionTracks::ReadItems(usize lane, const Interval<double>& time,
                                                   Array<ui::TrackItem>& out) noexcept {
    if (lane >= rows_.Size()) {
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
