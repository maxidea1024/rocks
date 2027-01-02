#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionStatus.h"

#include "AnimationCompositionEdits.h"

#include <AnimationTools/AnimationCompositionDraft.h>

namespace rocks::editor {

AnimationCompositionStatus
SummarizeAnimationComposition(const AnimationCompositionEdits& edits) noexcept {
    const AnimationCompositionDraft& draft = edits.Draft();
    usize segments = 0;
    bool hasNotice = edits.HasUnevenFrameRates() || !edits.UnusedSubstitutions().IsEmpty();
    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        segments += draft.SegmentCount(track);
        hasNotice = hasNotice || edits.IsShortTrack(track);
    }

    return SummarizeAnimationComposition(edits.Problems(), segments, hasNotice);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
