#include <UiFramework/Controls/EditableText.h>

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

AccessibleActions EditableText::GetAccessibleActions() const noexcept {
    return readOnly_ ? AccessibleActions() : AccessibleActions(AccessibleAction::SetText);
}

bool EditableText::PerformAccessibleAction(AccessibleAction action,
                                           const AccessibleArgument& argument) noexcept {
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
