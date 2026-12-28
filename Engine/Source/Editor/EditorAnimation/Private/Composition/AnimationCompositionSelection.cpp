#include "AnimationCompositionSelection.h"

#include "AnimationCompositionEdits.h"
#include "../Timeline/AnimationTimelineItem.h"

#include <Core/Move.h>
#include <ToolElements/Time/TrackLaneView.h>

namespace rocks::editor {

Result<void> ReadAnimationCompositionSelection(const ui::TrackLaneView& lanes,
                                               const AnimationCompositionEdits& edits,
                                               AnimationCompositionSelection& out) noexcept {
    out.sections.Clear();
    out.segments.Clear();
    Result<void> done = Result<void>::Success();
    lanes.ForEachSelected([&](ui::TrackItemId id) noexcept {
        const uint32 number = NumberOfTrackItem(id);
        if (!done) {
            return;
        }

        if (KindOfTrackItem(id) == AnimationTimelineItemKind::Section) {
            const Optional<uint32> section = edits.FindSection(number);
            done = section ? out.sections.TryPushBack(*section) : Move(done);
        } else if (KindOfTrackItem(id) == AnimationTimelineItemKind::Segment) {
            const auto segment = edits.FindSegment(number);
            done = segment ? out.segments.TryPushBack(*segment) : Move(done);
        }
    });
    out.sections.Sort();
    // 줄의 세그먼트는 시작 순서로 놓여 있다.
    out.segments.Sort([](const AnimationCompositionSegmentIndex& left,
                         const AnimationCompositionSegmentIndex& right) noexcept {
        return left.track != right.track ? left.track < right.track : left.segment < right.segment;
    });
    return done;
}

} // namespace rocks::editor
