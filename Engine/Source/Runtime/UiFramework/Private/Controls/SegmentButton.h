#pragma once

#include <UiFramework/Controls/CheckBox.h>

namespace rocks::ui {

// 세그먼트 컨트롤의 칸이다(Docs/Design/UiToolkit 31.5절 — SegmentedControl만 쓴다): 토글 체크
// 상자이고 하나 고름이면 접근성 역할이 RadioButton이다. 초점은 받지 않는다(초점은 컨트롤 하나 —
// 키보드는 컨트롤이 처리한다).
class SegmentButton final : public CheckBox {
    ROCKS_UI_ELEMENT(SegmentButton, CheckBox)

public:
    SegmentButton(Allocator& allocator, bool radio) noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;

private:
    bool radio_;
};

} // namespace rocks::ui
