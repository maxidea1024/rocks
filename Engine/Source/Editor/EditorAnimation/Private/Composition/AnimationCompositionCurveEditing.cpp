#include "AnimationCompositionCurveEditing.h"

#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"

namespace rocks::editor {

uint64 AnimationCompositionCurveEditing::Revision() noexcept {
    return edits_.Revision();
}

bool AnimationCompositionCurveEditing::CanEdit() const noexcept {
    return edits_.CanEdit();
}

bool AnimationCompositionCurveEditing::IsEditing() const noexcept {
    return edits_.IsEditing();
}

Allocator& AnimationCompositionCurveEditing::GetAllocator() const noexcept {
    return edits_.GetAllocator();
}

NamePool* AnimationCompositionCurveEditing::Names() const noexcept {
    return edits_.Names();
}

ObjectHandle AnimationCompositionCurveEditing::Skeleton() const noexcept {
    return edits_.Skeleton();
}

// ---- 읽기 ----

const AnimationCurveDraft& AnimationCompositionCurveEditing::Draft() const noexcept {
    return edits_.Draft().Curves();
}

const AnimationCurveDraft& AnimationCompositionCurveEditing::Stored() const noexcept {
    return edits_.Stored().Curves();
}

double AnimationCompositionCurveEditing::Length() const noexcept {
    return edits_.Draft().Length();
}

FrameRate AnimationCompositionCurveEditing::TimelineRate() const noexcept {
    return edits_.TimelineRate();
}

Text AnimationCompositionCurveEditing::NameText(Name name) const noexcept {
    return edits_.NameText(name);
}

Text AnimationCompositionCurveEditing::IssueText(uint32 curve) const noexcept {
    const AnimationCompositionDiagnostic* const issue = edits_.FindCurveIssue(curve);
    return issue != nullptr ? AnimationCompositionIssueText(*issue) : Text();
}

bool AnimationCompositionCurveEditing::IsTimeStretchCurve(uint32 curve) const noexcept {
    const Name name = edits_.Draft().TimeStretchCurve();
    return !name.IsNone() && edits_.Draft().Curves().FindCurve(name) == Optional<uint32>(curve);
}

// ---- 번호 ----

uint32 AnimationCompositionCurveEditing::CurveNumber(uint32 curve) const noexcept {
    return edits_.CurveNumber(curve);
}

Optional<uint32> AnimationCompositionCurveEditing::FindCurve(uint32 number) const noexcept {
    return edits_.FindCurve(number);
}

Optional<uint32> AnimationCompositionCurveEditing::FindStoredCurve(uint32 number) const noexcept {
    return edits_.FindStoredCurve(number);
}

uint32 AnimationCompositionCurveEditing::NewCurveNumber(uint32 id) const noexcept {
    return edits_.Numbers().CurveNumber(id);
}

// ---- 편집 ----

Result<void> AnimationCompositionCurveEditing::Edit(StringView title,
                                                    const AnimationCurveEdit& edit) noexcept {
    return edits_.Edit(title, AnimationCompositionDraftEdit::CreateLambda(
                                  [&edit](AnimationCompositionDraft& draft) noexcept {
                                      return edit.Execute(draft.Curves());
                                  }));
}

bool AnimationCompositionCurveEditing::BeginEdit() noexcept {
    return edits_.BeginEdit();
}

Result<void> AnimationCompositionCurveEditing::Preview(StringView title,
                                                       const AnimationCurveEdit& edit) noexcept {
    if (!edit.IsBound()) {
        return edits_.Preview(title, {});
    }

    return edits_.Preview(title, AnimationCompositionDraftEdit::CreateLambda(
                                     [&edit](AnimationCompositionDraft& draft) noexcept {
                                         return edit.Execute(draft.Curves());
                                     }));
}

void AnimationCompositionCurveEditing::EndEdit(bool applied) noexcept {
    edits_.EndEdit(applied);
}

} // namespace rocks::editor
