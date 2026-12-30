#include "AnimationCompositionSelection.h"

#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionWorkspace.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ToolElements/Time/TrackLaneView.h>

namespace rocks::editor {

Result<void> ReadAnimationCompositionSelection(const ui::TrackLaneView& lanes,
                                               const AnimationCompositionEdits& edits,
                                               AnimationCompositionSelection& out) noexcept {
    out.Clear();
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
        } else if (KindOfTrackItem(id) == AnimationTimelineItemKind::Event) {
            const Optional<uint32> event = edits.FindEvent(number);
            done = event ? out.events.TryPushBack(*event) : Move(done);
        }
    });
    out.sections.Sort();
    out.events.Sort();
    // 줄의 세그먼트는 시작 순서로 놓여 있다.
    out.segments.Sort([](const AnimationCompositionSegmentIndex& left,
                         const AnimationCompositionSegmentIndex& right) noexcept {
        return left.track != right.track ? left.track < right.track : left.segment < right.segment;
    });
    return done;
}

AnimationCompositionSelection
ReadAnimationCompositionSelection(const AnimationCompositionWorkspace& workspace,
                                  Allocator& allocator) noexcept {
    AnimationCompositionSelection picked(allocator);
    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    (void)workspace.edits->Revision();
    if (auto read = ReadAnimationCompositionSelection(workspace.timeline->Lanes(), *workspace.edits,
                                                      picked);
        !read) {
        Log::Warning(LogEditorAnimation, "The selected timeline items could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        picked.Clear();
    }

    return picked;
}

} // namespace rocks::editor
