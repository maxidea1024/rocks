#include "AnimationCompositionSegmentCommands.h"

#include "../AnimationClipSearch.h"
#include "../DraggedClips.h"
#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "AnimationCompositionSegmentText.h"
#include "AnimationCompositionTracks.h"

#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Time/TrackLaneView.h>

namespace rocks::editor {

namespace animation_composition_segment_commands {

constexpr StringView DeleteTitle = "Delete Segment";
constexpr StringView DeleteManyTitle = "Delete Segments";
constexpr StringView CutTitle = "Cut Segment";
constexpr StringView CutManyTitle = "Cut Segments";
constexpr StringView PasteTitle = "Paste Segment";
constexpr StringView PasteManyTitle = "Paste Segments";
constexpr StringView DuplicateTitle = "Duplicate Segment";
constexpr StringView DuplicateManyTitle = "Duplicate Segments";
constexpr StringView RevertTitle = "Revert To Parent";
constexpr StringView ResetTitle = "Reset Segment Length";

constexpr TextLiteral CopyFailedText =
    Loc("AnimationCompositionEditor.Edit.CopyFailed", "The segments could not be copied.");
constexpr TextLiteral ClipboardFailedText =
    Loc("AnimationCompositionEditor.Edit.ClipboardFailed", "The clipboard could not be read.");
constexpr TextLiteral OtherVersionText =
    Loc("AnimationCompositionEditor.Edit.PasteVersion",
        "The segments were copied with another version of the editor.");
constexpr TextLiteral DamagedText =
    Loc("AnimationCompositionEditor.Edit.PasteDamaged", "The copied segments are not complete.");
constexpr TextLiteral NoNameText =
    Loc("AnimationCompositionEditor.Edit.UnknownAnimation", "Unknown Animation",
        {.note = "Name of a copied animation that does not exist."});

// 넣은 것의 안쪽 번호를 화면의 번호로 더한다.
Result<void> AppendItems(const AnimationCompositionEdits& edits,
                         const AnimationCompositionInserted& inserted,
                         Array<ui::TrackItemId>& out) noexcept {
    for (const uint32 id : inserted.ids) {
        if (auto added = out.TryPushBack(ToTrackItemId(AnimationTimelineItemKind::Segment,
                                                       edits.Numbers().SegmentNumber(id)));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_composition_segment_commands

AnimationCompositionSegmentCommands::AnimationCompositionSegmentCommands(
    Allocator& allocator, const AnimationCompositionWorkspace& workspace) noexcept
    : allocator_(allocator), workspace_(workspace) {
}

void AnimationCompositionSegmentCommands::Notify(const Text& reason) const noexcept {
    workspace_.onNotice.ExecuteIfBound(reason);
}

AnimationCompositionSelection AnimationCompositionSegmentCommands::Read() const noexcept {
    return ReadAnimationCompositionSelection(workspace_, allocator_);
}

// ---- 되는 때 ----

Optional<AnimationCompositionSegmentIndex> AnimationCompositionSegmentCommands::FindBroken(
    const AnimationCompositionSelection& picked) const noexcept {
    for (const AnimationCompositionSegmentIndex& at : picked.segments) {
        if (workspace_.edits->SegmentState(at.track, at.segment) ==
            AnimationCompositionSegmentState::Broken) {
            return at;
        }
    }

    return {};
}

bool AnimationCompositionSegmentCommands::CanRemove() const noexcept {
    return workspace_.edits->CanEdit() && !Read().segments.IsEmpty();
}

bool AnimationCompositionSegmentCommands::CanCopy() const noexcept {
    const AnimationCompositionSelection picked = Read();
    return workspace_.platform.writeClipboardText != nullptr && !picked.segments.IsEmpty() &&
           !FindBroken(picked);
}

bool AnimationCompositionSegmentCommands::CanCut() const noexcept {
    return workspace_.edits->CanEdit() && CanCopy();
}

bool AnimationCompositionSegmentCommands::CanDuplicate() const noexcept {
    const AnimationCompositionSelection picked = Read();
    return workspace_.edits->CanEdit() && !picked.segments.IsEmpty() && !FindBroken(picked);
}

bool AnimationCompositionSegmentCommands::CanPaste() const noexcept {
    if (!workspace_.edits->CanEdit() || workspace_.platform.readClipboardText == nullptr) {
        return false;
    }

    // 메뉴를 그릴 때마다 묻는 것이라 읽지 못해도 알리지 않는다.
    String text(allocator_);
    return workspace_.platform.readClipboardText(text).IsOk() &&
           IsAnimationCompositionSegmentText(text.View());
}

bool AnimationCompositionSegmentCommands::CanResetLength() const noexcept {
    const AnimationCompositionSelection picked = Read();
    const AnimationCompositionDraft& draft = workspace_.edits->Draft();
    for (const AnimationCompositionSegmentIndex& at : picked.segments) {
        // ResetSegmentLength가 받는 클립만이다. 비교 방향 덕분에 NaN도 걸린다.
        const uint32 index = draft.FindSegmentValue(at.track, at.segment)->clip;
        const AnimationCompositionDraftClip* const clip =
            index < draft.Clips().Size() ? &draft.Clips()[index] : nullptr;
        if (clip == nullptr || !math::IsFinite(clip->length) || !(clip->length > 0.0) ||
            !math::IsFinite(clip->rateScale) || clip->rateScale == 0.0f) {
            return false;
        }
    }

    return workspace_.edits->CanEdit() && !picked.segments.IsEmpty();
}

Text AnimationCompositionSegmentCommands::CopyProblem() const noexcept {
    const Optional<AnimationCompositionSegmentIndex> broken = FindBroken(Read());
    const AnimationCompositionDiagnostic* const issue =
        broken ? workspace_.edits->FindSegmentIssue(broken->track, broken->segment) : nullptr;
    return issue != nullptr ? AnimationCompositionIssueText(*issue) : Text();
}

// ---- 지우기와 클립보드 ----

bool AnimationCompositionSegmentCommands::RemovePicked(StringView title,
                                                       StringView manyTitle) noexcept {
    const AnimationCompositionSelection picked = Read();
    if (picked.segments.IsEmpty()) {
        return false;
    }

    return workspace_.edits
        ->Edit(picked.segments.Size() > 1 ? manyTitle : title,
               AnimationCompositionDraftEdit::CreateLambda(
                   [&picked](AnimationCompositionDraft& draft) noexcept {
                       return draft.RemoveSegments(picked.segments.View());
                   }))
        .IsOk();
}

void AnimationCompositionSegmentCommands::Remove() noexcept {
    using namespace animation_composition_segment_commands;
    (void)RemovePicked(DeleteTitle, DeleteManyTitle);
}

bool AnimationCompositionSegmentCommands::Copy() noexcept {
    using namespace animation_composition_segment_commands;
    if (!CanCopy()) {
        return false;
    }

    const AnimationCompositionSelection picked = Read();
    const AnimationCompositionEdits& edits = *workspace_.edits;
    Array<AnimationCompositionCopiedSegment> copied(allocator_);
    Result<void> done = Result<void>::Success();
    for (const AnimationCompositionSegmentIndex& at : picked.segments) {
        done = done ? copied.TryPushBack(
                          {.clip = edits.SegmentClip(at.track, at.segment),
                           .value = *edits.Draft().FindSegmentValue(at.track, at.segment)})
                    : Move(done);
    }

    StringBuilder<> text(allocator_);
    if (done) {
        done = WriteAnimationCompositionSegmentText(copied.View(), text);
    }

    if (done) {
        done = workspace_.platform.writeClipboardText(text.View());
    }

    if (!done) {
        Log::Warning(LogEditorAnimation, "The selected segments could not be copied: {Error}",
                     ErrorCodeName(done.Error()));
        Notify(Text(CopyFailedText));
    }

    return done.IsOk();
}

void AnimationCompositionSegmentCommands::Cut() noexcept {
    using namespace animation_composition_segment_commands;
    // 되돌려 놓을 수 없는 것을 지우지 않는다.
    if (CanCut() && Copy()) {
        (void)RemovePicked(CutTitle, CutManyTitle);
    }
}

void AnimationCompositionSegmentCommands::Duplicate() noexcept {
    using namespace animation_composition_segment_commands;
    if (!CanDuplicate()) {
        return;
    }

    const AnimationCompositionSelection picked = Read();
    AnimationCompositionEdits& edits = *workspace_.edits;
    Array<ui::TrackItemId> items(allocator_);
    const auto done = edits.Edit(
        picked.segments.Size() > 1 ? DuplicateManyTitle : DuplicateTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            Array<AnimationCompositionNewSegment> copies(allocator_);
            AnimationCompositionInserted inserted(allocator_);
            for (usize index = 0; index < picked.segments.Size(); ++index) {
                const AnimationCompositionSegmentIndex& at = picked.segments[index];
                const AnimationCompositionSegment value =
                    *draft.FindSegmentValue(at.track, at.segment);
                // 초안에 든 클립이므로 가산 종류는 이미 맞다.
                auto added =
                    copies.TryPushBack({.clip = draft.Clips()[value.clip], .value = value});
                const bool isLast = index + 1 == picked.segments.Size() ||
                                    picked.segments[index + 1].track != at.track;
                if (added && isLast) {
                    const double end = draft.SegmentStart(at.track, at.segment) +
                                       draft.SegmentLength(at.track, at.segment);
                    added = InsertAnimationCompositionSegments(draft, at.track, end, Name{},
                                                               copies.View(), inserted);
                    added = added ? AppendItems(edits, inserted, items) : Move(added);
                    copies.Clear();
                }

                if (!added) {
                    return added;
                }
            }

            return Result<void>::Success();
        }));
    if (done && workspace_.IsReady()) {
        SelectAnimationTimelineItems(*workspace_.timeline, *workspace_.rows, items.View());
    }
}

// ---- 붙이기 ----

AnimationCompositionPasteSpot AnimationCompositionSegmentCommands::DefaultSpot() const noexcept {
    const AnimationCompositionSelection picked = Read();
    if (picked.segments.IsEmpty()) {
        return {.track = {}, .time = workspace_.timeline->CurrentTime()};
    }

    const AnimationCompositionSegmentIndex& last = picked.segments.Last();
    const AnimationCompositionDraft& draft = workspace_.edits->Draft();
    return {.track = workspace_.edits->TrackNumber(last.track),
            .time = draft.SegmentStart(last.track, last.segment) +
                    draft.SegmentLength(last.track, last.segment)};
}

bool AnimationCompositionSegmentCommands::ReadPasted(
    Span<const AnimationCompositionCopiedSegment> copied,
    Array<AnimationCompositionNewSegment>& out) noexcept {
    using namespace animation_composition_segment_commands;
    AnimationCompositionEdits& edits = *workspace_.edits;
    for (const AnimationCompositionCopiedSegment& segment : copied) {
        AnimationCompositionNewSegment made{.value = segment.value};
        Text reason = ReadAnimationCompositionNewSegment(edits, segment.clip, made);
        if (!reason.IsEmpty()) {
            Text name = edits.ClipName(segment.clip);
            Notify(NamedClipReason(copied.Size(), name.IsEmpty() ? Text(NoNameText) : Move(name),
                                   Move(reason)));
            return false;
        }

        if (auto added = out.TryPushBack(Move(made)); !added) {
            Notify(AnimationCompositionEditErrorText(added.Error()));
            return false;
        }
    }

    return true;
}

void AnimationCompositionSegmentCommands::Paste(
    const Optional<AnimationCompositionPasteSpot>& spot) noexcept {
    using namespace animation_composition_segment_commands;
    if (!CanPaste()) {
        return;
    }

    String text(allocator_);
    Array<AnimationCompositionCopiedSegment> copied(allocator_);
    if (auto read = workspace_.platform.readClipboardText(text); !read) {
        Log::Warning(LogEditorAnimation, "The clipboard could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        Notify(Text(ClipboardFailedText));
        return;
    }

    if (auto read = ReadAnimationCompositionSegmentText(text.View(), copied); !read) {
        Log::Warning(LogEditorAnimation, "The copied segments could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        Notify(Text(read.Error() == ErrorCode::Unsupported ? OtherVersionText : DamagedText));
        return;
    }

    Array<AnimationCompositionNewSegment> segments(allocator_);
    if (!ReadPasted(copied.View(), segments)) {
        return;
    }

    // 클립을 열면서 에셋을 다시 읽었을 수 있다. 자리는 그 뒤에 찾는다.
    AnimationCompositionEdits& edits = *workspace_.edits;
    const AnimationCompositionPasteSpot at = spot ? *spot : DefaultSpot();
    (void)edits.Revision();
    const Optional<uint32> track = at.track ? edits.FindTrack(*at.track) : Optional<uint32>(0u);
    if (!track) {
        // 메뉴를 연 뒤에 줄이 없어졌다.
        return;
    }

    if (const Optional<uint32> other = FindOtherAdditiveType(edits, track, segments.View())) {
        Notify(NamedClipReason(copied.Size(), edits.ClipName(copied[*other].clip),
                               AnimationCompositionEditErrorText(ErrorCode::TypeMismatch)));
        return;
    }

    const auto slot = workspace_.packages->Registry().Names()->TryIntern(DefaultAnimationSlotName);
    if (!slot) {
        Notify(AnimationCompositionEditErrorText(slot.Error()));
        return;
    }

    // 처리기는 캡처를 48바이트까지만 받는다.
    const auto paste = [&](AnimationCompositionDraft& draft,
                           Array<ui::TrackItemId>& items) noexcept {
        AnimationCompositionInserted inserted(allocator_);
        auto placed = InsertAnimationCompositionSegments(draft, *track, at.time, slot.Value(),
                                                         segments.View(), inserted);
        return placed ? AppendItems(edits, inserted, items) : Move(placed);
    };
    Array<ui::TrackItemId> items(allocator_);
    const auto done = edits.Edit(
        segments.Size() > 1 ? PasteManyTitle : PasteTitle,
        AnimationCompositionDraftEdit::CreateLambda(
            [&](AnimationCompositionDraft& draft) noexcept { return paste(draft, items); }));
    if (done && workspace_.IsReady()) {
        SelectAnimationTimelineItems(*workspace_.timeline, *workspace_.rows, items.View());
    }
}

// ---- 클립과 길이 ----

void AnimationCompositionSegmentCommands::ResetLength() noexcept {
    if (!CanResetLength()) {
        return;
    }

    const AnimationCompositionSelection picked = Read();
    (void)workspace_.edits->Edit(
        animation_composition_segment_commands::ResetTitle,
        AnimationCompositionDraftEdit::CreateLambda(
            [&picked](AnimationCompositionDraft& draft) noexcept {
                Result<void> done = Result<void>::Success();
                for (const AnimationCompositionSegmentIndex& at : picked.segments) {
                    done = done ? draft.ResetSegmentLength(at.track, at.segment) : Move(done);
                }

                return done;
            }));
}

bool AnimationCompositionSegmentCommands::CouldReplace(uint32 number, AssetId clip) const noexcept {
    const AnimationCompositionEdits& edits = *workspace_.edits;
    const auto at = edits.FindSegment(number);
    if (at && edits.IsChild()) {
        // 부모의 클립을 고르면 되돌린다. 가산인 클립의 종류는 바꿀 때 본다.
        const AssetId source = edits.ParentClip(at->track, at->segment);
        const bool isPlain = edits.FitsSubstitution(source, AdditiveType::None);
        return clip == source ||
               CouldUseAnimationClip(
                   *workspace_.packages, clip,
                   {.skeleton = edits.Skeleton(),
                    .additiveType = isPlain ? Optional<AdditiveType>(AdditiveType::None)
                                            : Optional<AdditiveType>()});
    }

    return at && CouldUseAnimationClip(*workspace_.packages, clip,
                                       {.skeleton = edits.Skeleton(),
                                        .additiveType = edits.TrackAdditiveType(
                                            at->track, Optional<uint32>(at->segment))});
}

void AnimationCompositionSegmentCommands::ReplaceClip(uint32 number, AssetId clip) noexcept {
    AnimationCompositionEdits& edits = *workspace_.edits;
    AnimationCompositionNewSegment replacement;
    if (const Text reason = ReadAnimationCompositionNewSegment(edits, clip, replacement);
        !reason.IsEmpty()) {
        Notify(reason);
        return;
    }

    (void)edits.Revision();
    const auto at = edits.FindSegment(number);
    if (!at) {
        return;
    }

    if (const Text reason = FindAnimationCompositionReplaceProblem(edits, *at, replacement);
        !reason.IsEmpty()) {
        Notify(reason);
        return;
    }

    (void)ReplaceAnimationCompositionClip(edits, *at, replacement);
}

bool AnimationCompositionSegmentCommands::CanRevert(uint32 number) const noexcept {
    const AnimationCompositionEdits& edits = *workspace_.edits;
    const auto at = edits.FindSegment(number);
    return at && edits.CanReplaceClip(at->track, at->segment) &&
           edits.HasSubstitution(edits.ParentClip(at->track, at->segment));
}

void AnimationCompositionSegmentCommands::RevertToParent(uint32 number) noexcept {
    AnimationCompositionEdits& edits = *workspace_.edits;
    (void)edits.Revision();
    if (!CanRevert(number)) {
        return;
    }

    const auto at = edits.FindSegment(number);
    const AssetId source = edits.ParentClip(at->track, at->segment);
    (void)edits.Substitute(animation_composition_segment_commands::RevertTitle, source, source);
}

} // namespace rocks::editor
