#pragma once

#include <UiCore/Element.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/KeyReply.h>

namespace rocks::ui {

class RichText;

// 리치 텍스트 링크 하나의 키보드 초점 자리다(Docs/Design/UiToolkit 27.7절 — UE가 링크마다 두는
// focusable SButton). RichText만 만든다. 그리지 않고 누름을 받지 않으며(보이기는 Visible —
// RichText::HitTestChildren이 뺀다), 크기는
// 그 링크의 첫 보이는 조각이다. Tab·Shift+Tab은 Application 탐색 그대로 이 자식들 사이를 돈다.
// 확인 동작(Enter·Space·패드 확인, 반복 아닌 KeyDown)이 링크를 연다. 외곽선은 그리지 않고(brush
// 없음) RichText가 링크의 모든 조각을 감싸 그린다. 말줄임으로 조각이 하나도 보이지 않으면 초점을
// 받지 않는다.
class RichTextLinkTarget final : public Element {
    ROCKS_UI_ELEMENT(RichTextLinkTarget, Element)

public:
    RichTextLinkTarget(Allocator& allocator, RichText& owner, usize index) noexcept;

    usize Index() const noexcept;
    void SetShown(bool shown) noexcept;
    bool IsShown() const noexcept;
    // 어느 사용자든 초점을 쥐고 있는지다.
    bool HasFocus() const noexcept;
    // 마지막으로 초점을 준 사용자다(마크업을 바꿀 때 같은 링크로 초점을 옮긴다).
    uint32 FocusUser() const noexcept;
    // 소유자 연결을 끊는다(RichText가 마크업을 바꾸거나 사라질 때 — 그 뒤 키·초점 통지를 보내지
    // 않고 초점을 받지 않는다).
    void Detach() noexcept;

    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    const StyleBrush* FocusOutlineBrush() const noexcept override;
    // 접근성 노드는 Link 역할, 글자는 그 링크가 가장 안쪽인 원문(객체는 alt — 비면 href, 그것도
    // 없으면 id)이다. 소유자와 끊겼거나 말줄임으로 숨은 링크는 노드를 내지 않는다(접근성 Excluded —
    // 27.7절).
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    // Invoke가 링크를 연다.
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;

private:
    // 접근성 제외를 지금 소유자·보이기에 맞춘다(실패는 경고 — 노드가 남을 뿐이다).
    void SyncAccessibility() noexcept;

    RichText* owner_ = nullptr;
    usize index_ = 0;
    uint32 focusCount_ = 0;
    uint32 focusUser_ = 0;
    // 배치 전에는 보이는 것으로 둔다(마크업을 바꿀 때 초점을 옮길 수 있게 — Arrange가 바로잡는다).
    bool shown_ = true;
    // SetAccessibility로 접근성 Excluded를 적용했는지다.
    bool accessibilityExcluded_ = false;
};

} // namespace rocks::ui
