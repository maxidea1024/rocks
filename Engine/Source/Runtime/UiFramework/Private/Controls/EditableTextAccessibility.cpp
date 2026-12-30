#include <UiFramework/Controls/EditableText.h>

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Text/AccessibleTextWriter.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

AccessibleRole EditableText::GetAccessibleRole() const noexcept {
    return AccessibleRole::TextEdit;
}

Text EditableText::DefaultAccessibleText() const noexcept {
    return hintText_.Clone();
}

Result<void> EditableText::GetAccessibleValue(AccessibleValue& value) const noexcept {
    value.kind = AccessibleValueKind::Text;
    value.readOnly = readOnly_;
    value.password = password_;
    return password_ ? Result<void>::Success() : value.text.TryAssign(text_.View());
}

Result<bool> EditableText::GetAccessibleTextContent(AccessibleTextContent& content) const noexcept {
    // 글꼴을 기다리는 동안에는 줄이 없지만 글은 준다.
    if (password_ || !label_ || !shaper_ ||
        (label_->Layout().Lines().IsEmpty() && !label_->IsTextPending())) {
        return Result<bool>::Success(false);
    }

    AccessibleTextWriter writer(allocator_, label_->GetGeometry().render, content);
    auto written = writer.AddLabel(*label_);
    if (written) {
        const usize end = writer.ByteCount();
        written = writer.Finish(*shaper_, math::Min(anchor_, end), math::Min(caret_, end));
    }

    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

uint64 EditableText::AccessibleTextRevision() const noexcept {
    return HashCombine(HashCombine(MixHash(shownRevision_), anchor_), caret_);
}

AccessibleActions EditableText::GetAccessibleActions() const noexcept {
    AccessibleActions actions;
    if (!readOnly_) {
        actions.Add(AccessibleAction::SetText);
    }

    if (!password_) {
        actions.Add(AccessibleAction::SelectText);
        actions.Add(AccessibleAction::RevealText);
    }

    return actions;
}

void EditableText::RevealRange(usize begin, usize end) noexcept {
    if (IsTextPending()) {
        return;
    }

    const auto first = label_->CaretPosition(begin, false);
    // 줄 끝에서 끝나는 구간이 다음 줄까지 보이게 하지 않는다.
    const auto last = label_->CaretPosition(end, end > begin);
    if (!first || !last) {
        return;
    }

    // 끝을 먼저 맞추고 처음을 맞춰, 다 들어가지 않으면 처음이 남는다.
    const Vec2 low{math::Min(first.Value().x, last.Value().x),
                   math::Min(first.Value().y, last.Value().y)};
    const Vec2 high{math::Max(first.Value().x, last.Value().x) + CaretWidth(),
                    math::Max(first.Value().y, last.Value().y) + label_->LineHeight()};
    scroll_ = {math::Min(math::Max(scroll_.x, high.x - viewSize_.x), low.x),
               math::Min(math::Max(scroll_.y, high.y - viewSize_.y), low.y)};
    ClampScroll();
    InvalidateArrangement();
}

bool EditableText::PerformAccessibleAction(AccessibleAction action,
                                           const AccessibleArgument& argument) noexcept {
    if (action == AccessibleAction::SelectText || action == AccessibleAction::RevealText) {
        if (password_ || !label_) {
            return false;
        }

        const usize begin = ByteOffset(argument.span.begin);
        const usize end = math::Max(begin, ByteOffset(argument.span.end));
        if (action == AccessibleAction::RevealText) {
            RevealRange(begin, end);
            return true;
        }

        // 조합은 caret 자리에 묶여 있다. 도중에 옮기지 않는다.
        if (composing_) {
            return false;
        }

        MoveCaret(begin, false);
        MoveCaret(end, true);
        return true;
    }

    if (action != AccessibleAction::SetText || readOnly_) {
        return false;
    }

    // 조합 중이면 버린다(조합 글자 위에 새 글자를 얹지 않는다).
    CancelComposition();
    StringBuilder<> clean(allocator_);
    if (!AppendInsertion(argument.text, clean)) {
        return false;
    }

    if (clean.View() == text_.View()) {
        return true;
    }

    Replace(0, text_.View().ByteCount(), clean.View());
    // 초점이 없는 칸은 확정할 기회(Enter·초점 나감)가 오지 않으므로 여기서 알린다. 초점이 있으면
    // 사용자가 확정한다.
    if (!focused_ && !contextMenu_.IsOpen()) {
        Commit(TextCommitReason::FocusLost);
    }

    return true;
}

} // namespace rocks::ui
