#include "AnimationCompositionTimingTracks.h"

#include "../Events/AnimationEventLabel.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineTimeText.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionTimingNumbers.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>

namespace rocks::editor {

namespace animation_composition_timing_tracks {

using Timing = AnimationCompositionTimingKind;
using State = AnimationCompositionTimingState;

constexpr float RowHeight = 24.0f;
// 줄을 찾는 글이다.
constexpr StringView FilterName = "Timing";

constexpr TextLiteral NumberText = Invariant("{Number}");
constexpr TextLiteral RowText =
    Loc("AnimationCompositionEditor.Timing.Row", "Timing",
        {.note = "Name of the timeline row that numbers events and sections in the order they "
                 "happen, and of the button that opens its menu."});
constexpr TextLiteral RowToolTip = Loc("AnimationCompositionEditor.Timing.RowToolTip",
                                       "The order in which sections start and events happen.\n"
                                       "Within one frame, the game calls immediate events first.");
constexpr TextLiteral NotReadyText =
    Loc("AnimationCompositionEditor.Timing.NotReady",
        "The timing cannot be shown until the segments, sections, and events with issues are "
        "fixed.");
constexpr TextLiteral TooManyText = Loc("AnimationCompositionEditor.Timing.TooMany",
                                        "There are too many events to show their timing.");
constexpr TextLiteral FailedText = Loc("AnimationCompositionEditor.Timing.Failed",
                                       "The timing could not be read. See the log for details.");

constexpr TextLiteral SectionText = Loc("AnimationCompositionEditor.Timing.Section",
                                        "{Number}. Section ''{Name}'': {Time} (frame {Frame})");
constexpr TextLiteral EventText = Loc("AnimationCompositionEditor.Timing.Event",
                                      "{Number}. Event ''{Name}'': {Time} (frame {Frame})");
constexpr TextLiteral EventBeginText =
    Loc("AnimationCompositionEditor.Timing.EventBegin",
        "{Number}. Start of event ''{Name}'': {Time} (frame {Frame})");
constexpr TextLiteral EventEndText =
    Loc("AnimationCompositionEditor.Timing.EventEnd",
        "{Number}. End of event ''{Name}'': {Time} (frame {Frame})");
constexpr TextLiteral ImmediateText =
    Loc("AnimationCompositionEditor.Timing.ImmediateEvent",
        "{Number}. Immediate event ''{Name}'': {Time} (frame {Frame})");
constexpr TextLiteral ImmediateBeginText =
    Loc("AnimationCompositionEditor.Timing.ImmediateEventBegin",
        "{Number}. Start of immediate event ''{Name}'': {Time} (frame {Frame})");
constexpr TextLiteral ImmediateEndText =
    Loc("AnimationCompositionEditor.Timing.ImmediateEventEnd",
        "{Number}. End of immediate event ''{Name}'': {Time} (frame {Frame})");
constexpr TextLiteral InClipText =
    Loc("AnimationCompositionEditor.Timing.InClip", "{Text}, in {Clip} (slot {Slot})",
        {.note = "Added to the timing of an event that is in an animation clip, not in the "
                 "composition. {Text} is the number, name and time of the event."});

const TextLiteral& ToolTipOf(Timing kind, bool isImmediate) noexcept {
    switch (kind) {
    case Timing::Event:
        return isImmediate ? ImmediateText : EventText;
    case Timing::EventBegin:
        return isImmediate ? ImmediateBeginText : EventBeginText;
    case Timing::EventEnd:
        return isImmediate ? ImmediateEndText : EventEndText;
    case Timing::Section:
        break;
    }

    return SectionText;
}

ui::ThemeSlot ColorOf(Timing kind, bool isImmediate) noexcept {
    switch (kind) {
    case Timing::Event:
    case Timing::EventBegin:
        return isImmediate ? ui::ThemeSlot::AccentOrange : ui::ThemeSlot::AccentPurple;
    case Timing::EventEnd:
        return ui::ThemeSlot::AccentPink;
    case Timing::Section:
        break;
    }

    return ui::ThemeSlot::AccentBlue;
}

// 번호를 구하지 못한 까닭이다. 구했으면 비어 있다.
Text ProblemOf(State state) noexcept {
    switch (state) {
    case State::Ready:
        break;
    case State::NotReady:
        return Text(NotReadyText);
    case State::TooMany:
        return Text(TooManyText);
    case State::Failed:
        return Text(FailedText);
    }

    return {};
}

// 줄이 쥔 표식의 사본이다. TimingItem이 채운 것만 옮긴다.
ui::TrackItem CopyOf(const ui::TrackItem& item) noexcept {
    ui::TrackItem copy;
    copy.id = item.id;
    copy.kind = item.kind;
    copy.start = item.start;
    copy.end = item.end;
    copy.color = item.color;
    copy.name = item.name.Clone();
    copy.toolTip = item.toolTip.Clone();
    return copy;
}

} // namespace animation_composition_timing_tracks

AnimationCompositionTimingTracks::AnimationCompositionTimingTracks(
    AnimationCompositionEdits& edits, AnimationCompositionTimingNumbers& numbers) noexcept
    : edits_(edits), numbers_(numbers), group_(edits.GetAllocator()), items_(edits.GetAllocator()) {
}

AnimationCompositionTimingTracks::~AnimationCompositionTimingTracks() noexcept = default;

void AnimationCompositionTimingTracks::SetOptions(const AnimationTimingOptions& options) noexcept {
    revision_ += options != options_ ? 1u : 0u;
    options_ = options;
}

void AnimationCompositionTimingTracks::SetRowMenu(RowMenu&& menu) noexcept {
    rowMenu_ = Move(menu);
    ++revision_;
}

// ---- 줄 ----

uint64 AnimationCompositionTimingTracks::Revision() noexcept {
    const uint64 read = numbers_.Revision();
    // 묶음이 열린 동안에는 짓지 않는다. 줄의 수가 바뀌면 화면이 되돌릴 줄을 잃는다.
    const auto passes = AnimationTimelineRowGroup::RowFilter::CreateLambda([this](uint32) noexcept {
        return group_.Matches(animation_composition_timing_tracks::FilterName);
    });
    const bool isBuilt = !edits_.IsEditing() && group_.Update(0, passes);
    revision_ += read != numbersRevision_ || isBuilt ? 1u : 0u;
    numbersRevision_ = read;
    return revision_;
}

AnimationTimelineRow AnimationCompositionTimingTracks::RowAt(usize lane) const noexcept {
    using namespace animation_composition_timing_tracks;
    AnimationTimelineRow row;
    if (lane >= group_.Count()) {
        return row;
    }

    row.name = Text(RowText);
    row.toolTip = Text(RowToolTip);
    row.menuLabel = rowMenu_.IsBound() ? Text(RowText) : Text();
    if (Text problem = ProblemOf(numbers_.State()); !problem.IsEmpty()) {
        row.icon = ui::icons::Warning;
        row.iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Warning);
        row.iconToolTip = Move(problem);
    }

    return row;
}

void AnimationCompositionTimingTracks::SetCollapsed(usize lane, bool collapsed) noexcept {
    // 딸린 줄이 없다.
    (void)lane;
    (void)collapsed;
}

void AnimationCompositionTimingTracks::ShowAllRows() noexcept {
    group_.ShowAll();
}

Result<void> AnimationCompositionTimingTracks::SetFilter(StringView text) noexcept {
    return group_.SetFilter(text);
}

Result<void> AnimationCompositionTimingTracks::FillRowMenu(usize lane,
                                                           ui::MenuBuilder& menu) noexcept {
    return lane < group_.Count() && rowMenu_.IsBound() ? rowMenu_.Execute(menu)
                                                       : Result<void>::Success();
}

void AnimationCompositionTimingTracks::SetEditing(bool isEditing) noexcept {
    // 줄에 끌 것이 없다.
    (void)isEditing;
}

usize AnimationCompositionTimingTracks::LaneCount() const noexcept {
    return group_.Count();
}

ui::TrackLane AnimationCompositionTimingTracks::LaneAt(usize lane) const noexcept {
    (void)lane;
    ui::TrackLane shape;
    shape.height = animation_composition_timing_tracks::RowHeight;
    shape.hasMarkers = true;
    shape.joinsMarkers = true;
    return shape;
}

// ---- 항목 ----

bool AnimationCompositionTimingTracks::IsShown(
    const AnimationCompositionTiming& timing) const noexcept {
    using namespace animation_composition_timing_tracks;
    switch (timing.kind) {
    case Timing::Section:
        return options_.showsSections;
    case Timing::EventEnd:
        return options_.showsEventEnds;
    case Timing::Event:
    case Timing::EventBegin:
        break;
    }

    return numbers_.EventOf(timing)->immediate ? options_.showsImmediateEvents
                                               : options_.showsEvents;
}

Text AnimationCompositionTimingTracks::TimingToolTip(uint32 index) const noexcept {
    using namespace animation_composition_timing_tracks;
    const AnimationCompositionTiming& timing = numbers_.Timings()[index];
    const ClipEvent* const event = numbers_.EventOf(timing);
    const Text name = event != nullptr ? AnimationEventLabel(edits_.NameText(
                                             !event->name.IsNone() ? event->name : event->type))
                                       : edits_.NameText(numbers_.SectionNameOf(timing));
    const auto timeText = [&](ui::TimeDisplay display) noexcept {
        return AnimationTimelineTimeText(edits_.GetAllocator(),
                                         static_cast<double>(timing.position), display,
                                         edits_.TimelineRate());
    };
    Text text = ToolTipOf(timing.kind, event != nullptr && event->immediate)
                    .Format({{"Number", index + 1},
                             {"Name", name},
                             {"Time", timeText(ui::TimeDisplay::Seconds)},
                             {"Frame", timeText(ui::TimeDisplay::Frames)}});
    const AssetId clip = numbers_.ClipOf(timing);
    return clip.IsNull() ? Move(text)
                         : InClipText.Format({{"Text", text},
                                              {"Clip", edits_.ClipName(clip)},
                                              {"Slot", edits_.NameText(numbers_.SlotOf(timing))}});
}

ui::TrackItem AnimationCompositionTimingTracks::TimingItem(uint32 index) const noexcept {
    using namespace animation_composition_timing_tracks;
    const AnimationCompositionTiming& timing = numbers_.Timings()[index];
    const ClipEvent* const event = numbers_.EventOf(timing);
    ui::TrackItem item;
    item.id = ToTrackItemId(AnimationTimelineItemKind::Timing, index + 1);
    item.kind = ui::TrackItemKind::Marker;
    item.start = static_cast<double>(timing.position);
    item.end = item.start;
    item.color =
        ui::ColorRef::FromTheme(ColorOf(timing.kind, event != nullptr && event->immediate));
    item.name = NumberText.Format({{"Number", index + 1}});
    item.toolTip = TimingToolTip(index);
    return item;
}

Result<void> AnimationCompositionTimingTracks::UpdateItems() noexcept {
    if (itemsRevision_ == Optional<uint64>(revision_)) {
        return Result<void>::Success();
    }

    itemsRevision_ = {};
    items_.Clear();
    const Span<const AnimationCompositionTiming> timings = numbers_.Timings();
    for (uint32 index = 0; index < timings.Size(); ++index) {
        if (!IsShown(timings[index])) {
            continue;
        }

        if (auto added = items_.TryPushBack(TimingItem(index)); !added) {
            return added;
        }
    }

    itemsRevision_ = revision_;
    return Result<void>::Success();
}

Result<void> AnimationCompositionTimingTracks::ReadItems(usize lane, const Interval<double>& time,
                                                         Array<ui::TrackItem>& out) noexcept {
    using namespace animation_composition_timing_tracks;
    if (lane >= group_.Count()) {
        return Result<void>::Success();
    }

    auto done = UpdateItems();
    for (usize index = 0; done && index < items_.Size(); ++index) {
        if (time.Contains(items_[index].start)) {
            done = out.TryPushBack(CopyOf(items_[index]));
        }
    }

    return done;
}

Result<usize> AnimationCompositionTimingTracks::FindItem(ui::TrackItemId id,
                                                         ui::TrackItem& out) noexcept {
    // 번호는 항목이 아니라 자리다. 다시 구하면 다른 것을 가리키므로 고르지 못하게 한다.
    (void)id;
    (void)out;
    return Result<usize>::Failure(ErrorCode::NotFound);
}

Result<void> AnimationCompositionTimingTracks::MoveItems(Span<const ui::TrackItemPlace> places,
                                                         ui::EditChange change) noexcept {
    (void)places;
    (void)change;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void>
AnimationCompositionTimingTracks::RemoveItems(Span<const ui::TrackItemId> items) noexcept {
    (void)items;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::editor
