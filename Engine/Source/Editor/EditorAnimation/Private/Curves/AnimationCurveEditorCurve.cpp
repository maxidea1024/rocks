#include "AnimationCurveEditorCurve.h"

#include <Core/Move.h>

namespace rocks::editor {

AnimationCurveEditorCurve::CopySource::CopySource(Allocator& allocator,
                                                  AnimationCurveEditorCurve& owner) noexcept
    : TangentCurveSource(allocator, owner.copy_, Text(), LinearColor::White()), owner_(owner) {
}

void AnimationCurveEditorCurve::CopySource::OnChanged(ui::EditChange) noexcept {
    owner_.value_.Reset();
    owner_.isEdited = true;
    owner_.onEdited_.ExecuteIfBound(owner_);
}

AnimationCurveEditorCurve::AnimationCurveEditorCurve(Allocator& allocator, uint32 number,
                                                     EditedHandler&& onEdited) noexcept
    : number_(number), onEdited_(Move(onEdited)), copy_(allocator), source_(allocator, *this) {
}

Result<void> AnimationCurveEditorCurve::SetValue(const SharedPtr<const ClipCurve>& value) noexcept {
    // 초안의 커브는 바뀌지 않는 값이다. 같은 것을 가리키면 값도 같다.
    if (!value || value == value_) {
        return Result<void>::Success();
    }

    auto copied = copy_.TryCopyFrom(value->curve);
    if (copied) {
        value_ = value;
    }

    return copied;
}

bool AnimationCurveEditorCurve::SetLook(Text&& name, const LinearColor& color) noexcept {
    if (source_.name.IsIdentical(name) && source_.color == color) {
        return false;
    }

    source_.name = Move(name);
    source_.color = color;
    return true;
}

void AnimationCurveEditorCurve::SetReadOnly(bool isReadOnly) noexcept {
    source_.SetReadOnly(isReadOnly);
}

} // namespace rocks::editor
