#include "RichTextLinkTarget.h"

#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::ui {

RichTextLinkTarget::RichTextLinkTarget(Allocator& allocator, RichText& owner, usize index) noexcept
    : Element(allocator), owner_(&owner), index_(index) {
}

usize RichTextLinkTarget::Index() const noexcept {
    return index_;
}

void RichTextLinkTarget::SetShown(bool shown) noexcept {
    shown_ = shown;
}

bool RichTextLinkTarget::IsShown() const noexcept {
    return shown_;
}

bool RichTextLinkTarget::HasFocus() const noexcept {
    return focusCount_ != 0;
}

void RichTextLinkTarget::Detach() noexcept {
    owner_ = nullptr;
}

bool RichTextLinkTarget::SupportsKeyboardFocus() const noexcept {
    return shown_ && owner_ != nullptr;
}

KeyReply RichTextLinkTarget::OnKeyEvent(const KeyEvent& key) noexcept {
    // 확인 동작(Enter·Space·패드 확인)의 반복 아닌 누름이 연다(UE SButton 확인 키).
    if (!owner_ || !shown_ || key.action != NavigationAction::Accept) {
        return Element::OnKeyEvent(key);
    }

    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat) {
        (void)owner_->ActivateLink(index_);
    }

    return KeyReply::Handled();
}

uint32 RichTextLinkTarget::FocusUser() const noexcept {
    return focusUser_;
}

void RichTextLinkTarget::OnFocusReceived(uint32 user) noexcept {
    ++focusCount_;
    focusUser_ = user;
    if (owner_) {
        owner_->OnLinkFocusChanged();
    }
}

void RichTextLinkTarget::OnFocusLost(uint32) noexcept {
    if (focusCount_ != 0) {
        --focusCount_;
    }

    if (owner_) {
        owner_->OnLinkFocusChanged();
    }
}

const StyleBrush* RichTextLinkTarget::FocusOutlineBrush() const noexcept {
    // 첫 조각만 감싸지 않게 RichText가 링크의 모든 조각을 감싸 그린다.
    return nullptr;
}

} // namespace rocks::ui
