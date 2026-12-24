#pragma once

#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

// 펼침 영역의 머리 버튼이다(Docs/Design/UiToolkit 31.6절 — ExpandableArea만 쓴다): 초점을 받는
// 머리가 접근성 펼침 상태를 알린다(화면 판독기가 초점 노드에서 읽는다).
class ExpandableHeaderButton final : public Button {
    ROCKS_UI_ELEMENT(ExpandableHeaderButton, Button)

public:
    explicit ExpandableHeaderButton(Allocator& allocator) noexcept;

    void SetExpandedState(bool expanded) noexcept;
    AccessibleState GetAccessibleState() const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;

private:
    bool expanded_ = true;
};

} // namespace rocks::ui
