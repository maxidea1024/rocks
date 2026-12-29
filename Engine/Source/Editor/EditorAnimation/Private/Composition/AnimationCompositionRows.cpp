#include "AnimationCompositionRows.h"

#include "../Curves/AnimationCurveTracks.h"
#include "../Events/AnimationEventTracks.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineRowStack.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionTimingTracks.h"
#include "AnimationCompositionTracks.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace animation_composition_rows {

constexpr StringView DeleteSectionTitle = "Delete Section";
constexpr StringView DeleteSectionsTitle = "Delete Sections";
constexpr StringView DeleteSegmentTitle = "Delete Segment";
constexpr StringView DeleteSegmentsTitle = "Delete Segments";
constexpr StringView DeleteEventTitle = "Delete Event";
constexpr StringView DeleteEventsTitle = "Delete Events";
constexpr StringView DeleteItemsTitle = "Delete Items";

// 저장된 자리로 나눈 지울 것이다.
struct Removed {
    explicit Removed(Allocator& allocator) noexcept
        : events(allocator), sections(allocator), segments(allocator) {
    }

    Array<uint32> events;
    Array<uint32> sections;
    Array<AnimationCompositionSegmentIndex> segments;
};

Result<void> Collect(const AnimationCompositionEdits& edits, ui::TrackItemId id,
                     Removed& out) noexcept {
    const uint32 number = NumberOfTrackItem(id);
    auto done = Result<void>::Failure(ErrorCode::NotFound);
    if (KindOfTrackItem(id) == AnimationTimelineItemKind::Event) {
        const auto event = edits.FindStoredEvent(number);
        done = event ? out.events.TryPushBack(*event) : Move(done);
    } else if (KindOfTrackItem(id) == AnimationTimelineItemKind::Section) {
        const auto section = edits.FindStoredSection(number);
        done = section ? out.sections.TryPushBack(*section) : Move(done);
    } else if (KindOfTrackItem(id) == AnimationTimelineItemKind::Segment) {
        const auto segment = edits.FindStoredSegment(number);
        done = segment ? out.segments.TryPushBack(*segment) : Move(done);
    }

    return done;
}

StringView TitleOf(const Removed& removed) noexcept {
    const usize events = removed.events.Size();
    const usize sections = removed.sections.Size();
    const usize segments = removed.segments.Size();
    const usize total = events + sections + segments;
    if (events == total) {
        return events > 1 ? DeleteEventsTitle : DeleteEventTitle;
    }

    if (sections == total) {
        return sections > 1 ? DeleteSectionsTitle : DeleteSectionTitle;
    }

    if (segments == total) {
        return segments > 1 ? DeleteSegmentsTitle : DeleteSegmentTitle;
    }

    return DeleteItemsTitle;
}

} // namespace animation_composition_rows

Result<void> ConnectAnimationCompositionRows(AnimationTimelineRowStack& rows,
                                             AnimationCompositionEdits& edits,
                                             AnimationCompositionTracks& tracks,
                                             AnimationEventTracks& events,
                                             AnimationCurveTracks& curves,
                                             AnimationCompositionTimingTracks* timing) noexcept {
    using Kind = AnimationTimelineItemKind;
    using Part = AnimationTimelineRowStack::Part;
    constexpr usize MaxParts = 4;
    Part parts[MaxParts];
    usize count = 0;
    parts[count++] = {.source = &tracks,
                      .kinds = AnimationTimelineKinds(Kind::Section, Kind::Segment, Kind::Track)};
    if (timing != nullptr) {
        parts[count++] = {.source = timing, .kinds = AnimationTimelineKinds(Kind::Timing)};
    }

    parts[count++] = {.source = &events,
                      .kinds = AnimationTimelineKinds(Kind::Event, Kind::EventTrack)};
    parts[count++] = {.source = &curves, .kinds = AnimationTimelineKinds(Kind::Curve)};
    return rows.Initialize(
        {.parts = Span<const Part>(parts, count),
         .beginGroup =
             Delegate<bool()>::CreateLambda([&edits]() noexcept { return edits.BeginEdit(); }),
         .endGroup = Delegate<void(bool)>::CreateLambda(
             [&edits](bool applied) noexcept { edits.EndEdit(applied); }),
         .removeItems = Delegate<Result<void>(Span<const ui::TrackItemId>)>::CreateLambda(
             [&edits](Span<const ui::TrackItemId> items) noexcept {
                 return RemoveAnimationCompositionItems(edits, items);
             })});
}

Result<void> RemoveAnimationCompositionItems(AnimationCompositionEdits& edits,
                                             Span<const ui::TrackItemId> items) noexcept {
    using namespace animation_composition_rows;
    if (!edits.CanEdit()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (items.IsEmpty()) {
        return Result<void>::Success();
    }

    // Preview는 늘 처음 값에서 시작하므로 처음 자리로 찾는다.
    Removed removed(edits.GetAllocator());
    for (const ui::TrackItemId id : items) {
        if (auto added = Collect(edits, id, removed); !added) {
            return added;
        }
    }

    // 세그먼트를 지우면 연결된 이벤트와 섹션이 움직이므로 세그먼트를 마지막에 지운다.
    return edits.Preview(TitleOf(removed),
                         AnimationCompositionDraftEdit::CreateLambda(
                             [&removed](AnimationCompositionDraft& draft) noexcept {
                                 auto done = Result<void>::Success();
                                 if (!removed.events.IsEmpty()) {
                                     done = draft.Events().RemoveEvents(removed.events.View());
                                 }

                                 if (done && !removed.sections.IsEmpty()) {
                                     done = draft.RemoveSections(removed.sections.View());
                                 }

                                 if (done && !removed.segments.IsEmpty()) {
                                     done = draft.RemoveSegments(removed.segments.View());
                                 }

                                 return done;
                             }));
}

Optional<uint32> FindAnimationCompositionTrack(const AnimationTimelineRowSource& rows,
                                               usize lane) noexcept {
    const ui::TrackItemId row = rows.RowAt(lane).id;
    return KindOfTrackItem(row) == AnimationTimelineItemKind::Track
               ? Optional<uint32>(NumberOfTrackItem(row))
               : Optional<uint32>();
}

Optional<uint32> FindAnimationCompositionEventTrack(const AnimationTimelineRowSource& rows,
                                                    usize lane) noexcept {
    const ui::TrackItemId row = rows.RowAt(lane).id;
    return KindOfTrackItem(row) == AnimationTimelineItemKind::EventTrack
               ? Optional<uint32>(NumberOfTrackItem(row))
               : Optional<uint32>();
}

Optional<uint32> FindAnimationCompositionCurve(const AnimationTimelineRowSource& rows,
                                               usize lane) noexcept {
    const ui::TrackItemId row = rows.RowAt(lane).id;
    return KindOfTrackItem(row) == AnimationTimelineItemKind::Curve
               ? Optional<uint32>(NumberOfTrackItem(row))
               : Optional<uint32>();
}

} // namespace rocks::editor
