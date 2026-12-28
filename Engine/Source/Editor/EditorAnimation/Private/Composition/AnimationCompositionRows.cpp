#include "AnimationCompositionRows.h"

#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineRowStack.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionTracks.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace animation_composition_rows {

constexpr StringView DeleteSectionTitle = "Delete Section";
constexpr StringView DeleteSectionsTitle = "Delete Sections";
constexpr StringView DeleteSegmentTitle = "Delete Segment";
constexpr StringView DeleteSegmentsTitle = "Delete Segments";
constexpr StringView DeleteItemsTitle = "Delete Items";

} // namespace animation_composition_rows

Result<void> ConnectAnimationCompositionRows(AnimationTimelineRowStack& rows,
                                             AnimationCompositionEdits& edits,
                                             AnimationCompositionTracks& tracks) noexcept {
    using Kind = AnimationTimelineItemKind;
    const AnimationTimelineRowStack::Part parts[] = {
        {.source = &tracks,
         .kinds = AnimationTimelineKinds(Kind::Section, Kind::Segment, Kind::Track)}};
    return rows.Initialize(
        {.parts = Span<const AnimationTimelineRowStack::Part>(parts),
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
    Array<uint32> sections(edits.GetAllocator());
    Array<AnimationCompositionSegmentIndex> segments(edits.GetAllocator());
    for (const ui::TrackItemId id : items) {
        const uint32 number = NumberOfTrackItem(id);
        auto added = Result<void>::Failure(ErrorCode::NotFound);
        if (KindOfTrackItem(id) == AnimationTimelineItemKind::Section) {
            const auto section = edits.FindStoredSection(number);
            added = section ? sections.TryPushBack(*section) : Move(added);
        } else if (KindOfTrackItem(id) == AnimationTimelineItemKind::Segment) {
            const auto segment = edits.FindStoredSegment(number);
            added = segment ? segments.TryPushBack(*segment) : Move(added);
        }

        if (!added) {
            return added;
        }
    }

    const bool isMixed = !sections.IsEmpty() && !segments.IsEmpty();
    const StringView title = isMixed ? DeleteItemsTitle
                             : !sections.IsEmpty()
                                 ? (sections.Size() > 1 ? DeleteSectionsTitle : DeleteSectionTitle)
                                 : (segments.Size() > 1 ? DeleteSegmentsTitle : DeleteSegmentTitle);
    // 세그먼트를 지우면 연결된 섹션이 움직이므로 섹션을 먼저 지운다.
    return edits.Preview(
        title, AnimationCompositionDraftEdit::CreateLambda(
                   [&sections, &segments](AnimationCompositionDraft& draft) noexcept {
                       auto removed = sections.IsEmpty() ? Result<void>::Success()
                                                         : draft.RemoveSections(sections.View());
                       return removed && !segments.IsEmpty() ? draft.RemoveSegments(segments.View())
                                                             : Move(removed);
                   }));
}

Optional<uint32> FindAnimationCompositionTrack(const AnimationTimelineRowSource& rows,
                                               usize lane) noexcept {
    const ui::TrackItemId row = rows.RowAt(lane).id;
    return KindOfTrackItem(row) == AnimationTimelineItemKind::Track
               ? Optional<uint32>(NumberOfTrackItem(row))
               : Optional<uint32>();
}

} // namespace rocks::editor
