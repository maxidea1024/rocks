#include "RichTextLinkTarget.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogRichTextLinkTarget{"UiFramework.RichText"};

} // namespace

RichTextLinkTarget::RichTextLinkTarget(Allocator& allocator, RichText& owner, usize index) noexcept
    : Element(allocator), owner_(&owner), index_(index) {
}

usize RichTextLinkTarget::Index() const noexcept {
    return index_;
}

void RichTextLinkTarget::SetShown(bool shown) noexcept {
    if (shown_ != shown) {
        shown_ = shown;
        SyncAccessibility();
    }
}

bool RichTextLinkTarget::IsShown() const noexcept {
    return shown_;
}

bool RichTextLinkTarget::HasFocus() const noexcept {
    return focusCount_ != 0;
}

void RichTextLinkTarget::Detach() noexcept {
    owner_ = nullptr;
    SyncAccessibility();
}

void RichTextLinkTarget::SyncAccessibility() noexcept {
    // 보이기 값과 섞지 않도록 적용한 표지와 비교한다(IsAccessible은 Hidden·Collapsed도 본다).
    const bool excluded = !owner_ || !shown_;
    if (excluded == accessibilityExcluded_) {
        return;
    }

    const AccessibleBehavior behavior =
        excluded ? AccessibleBehavior::Excluded : AccessibleBehavior::Auto;
    if (auto set = SetAccessibility({}, {}, behavior, behavior, false); set) {
        accessibilityExcluded_ = excluded;
    } else {
        Log::Warning(LogRichTextLinkTarget,
                     "A rich text link accessibility state could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }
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

AccessibleRole RichTextLinkTarget::GetAccessibleRole() const noexcept {
    return AccessibleRole::Link;
}

Text RichTextLinkTarget::DefaultAccessibleText() const noexcept {
    if (!owner_ || index_ >= owner_->links_.Size()) {
        return Text();
    }

    // 글자가 모두 안쪽 링크 몫이면(링크 안 링크) 주소, 그것도 없으면 id로 이름 짓는다(27.7절).
    const RichText::LinkRecord& record = owner_->links_[index_];
    if (!record.text.IsEmpty()) {
        return Text::FromValue(record.text.View());
    }

    const RichTextLink link = owner_->Link(index_);
    return Text::FromValue(!link.Href().IsEmpty() ? link.Href() : link.Id());
}

const StyleBrush* RichTextLinkTarget::FocusOutlineBrush() const noexcept {
    // 첫 조각만 감싸지 않게 RichText가 링크의 모든 조각을 감싸 그린다.
    return nullptr;
}

AccessibleActions RichTextLinkTarget::GetAccessibleActions() const noexcept {
    return owner_ && shown_ ? AccessibleActions(AccessibleAction::Invoke) : AccessibleActions();
}

bool RichTextLinkTarget::PerformAccessibleAction(AccessibleAction action,
                                                 const AccessibleArgument&) noexcept {
    return action == AccessibleAction::Invoke && owner_ && shown_ &&
           static_cast<bool>(owner_->ActivateLink(index_));
}

} // namespace rocks::ui
