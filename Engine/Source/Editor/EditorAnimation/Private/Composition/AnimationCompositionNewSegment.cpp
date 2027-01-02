#include "AnimationCompositionNewSegment.h"

#include "../EditorAnimationLog.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"

#include <AnimationTools/AnimationCompositionDraft.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

Text ReadAnimationCompositionNewSegment(AnimationCompositionEdits& edits, AssetId clip,
                                        AnimationCompositionNewSegment& out) noexcept {
    const auto opened = edits.OpenClip(clip);
    if (!opened) {
        Log::Warning(LogEditorAnimation, "The animation clip {Clip} could not be opened ({Error})",
                     clip, ErrorCodeName(opened.Error()));
        return AnimationCompositionClipNotOpenedText();
    }

    if (const AnimationClipProblem problem =
            edits.ReadClip(opened.Value(), out.clip, out.additiveType);
        problem != AnimationClipProblem::None) {
        return AnimationCompositionClipProblemText(problem);
    }

    return out.clip.length > 0.0 ? Text() : AnimationCompositionEmptyClipText();
}

Optional<uint32>
FindOtherAdditiveType(const AnimationCompositionEdits& edits, const Optional<uint32>& track,
                      Span<const AnimationCompositionNewSegment> segments) noexcept {
    Optional<AdditiveType> wanted =
        track ? edits.TrackAdditiveType(*track, {}) : Optional<AdditiveType>();
    for (uint32 index = 0; index < segments.Size(); ++index) {
        if (!wanted) {
            wanted = segments[index].additiveType;
        } else if (segments[index].additiveType != *wanted) {
            return Optional<uint32>(index);
        }
    }

    return {};
}

Text FindAnimationCompositionReplaceProblem(
    const AnimationCompositionEdits& edits, AnimationCompositionSegmentIndex at,
    const AnimationCompositionNewSegment& replacement) noexcept {
    bool fits = false;
    if (edits.IsChild()) {
        fits = edits.FitsSubstitution(edits.ParentClip(at.track, at.segment),
                                      replacement.additiveType);
    } else {
        const Optional<AdditiveType> wanted =
            edits.TrackAdditiveType(at.track, Optional<uint32>(at.segment));
        fits = !wanted || *wanted == replacement.additiveType;
    }

    return fits ? Text() : AnimationCompositionEditErrorText(ErrorCode::TypeMismatch);
}

Result<void>
ReplaceAnimationCompositionClip(AnimationCompositionEdits& edits,
                                AnimationCompositionSegmentIndex at,
                                const AnimationCompositionNewSegment& replacement) noexcept {
    constexpr StringView Title = "Replace Animation";
    if (edits.IsChild()) {
        return edits.Substitute(Title, edits.ParentClip(at.track, at.segment),
                                replacement.clip.asset);
    }

    return edits.Edit(
        Title,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            return draft.ReplaceSegmentClip(at.track, at.segment, replacement.clip);
        }));
}

Result<void> InsertAnimationCompositionSegments(AnimationCompositionDraft& draft, uint32 track,
                                                double time, Name newSlot,
                                                Span<const AnimationCompositionNewSegment> segments,
                                                AnimationCompositionInserted& out) noexcept {
    out.ids.Clear();
    out.track = track;
    if (draft.TrackCount() == 0) {
        auto added = draft.AddTrack(newSlot);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        out.track = added.Value();
    }

    double at = time;
    for (const AnimationCompositionNewSegment& segment : segments) {
        const auto placed = segment.value
                                ? draft.InsertSegment(out.track, at, segment.clip, *segment.value)
                                : draft.InsertSegment(out.track, at, segment.clip);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        const double start = draft.SegmentStart(out.track, placed.Value());
        if (out.ids.IsEmpty()) {
            out.start = start;
        }

        if (auto kept = out.ids.TryPushBack(draft.SegmentId(out.track, placed.Value())); !kept) {
            return kept;
        }

        at = start + draft.SegmentLength(out.track, placed.Value());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
