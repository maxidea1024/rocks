#pragma once

#include <UiCore/Element.h>
#include <UiCore/Styles/ToolBarStyle.h>

namespace rocks::ui {

// 툴바 구분선 블록이다(Docs/Design/UiToolkit 32.4절 — UE SToolBarSeparatorBlock). 세로 선 하나를
// 툴바 스타일 separator brush·두께(separatorThickness — 기본 2)·여백(separatorPadding)으로 그린다.
// 원하는 폭은 두께 + 좌우 여백이고 높이는 줄 높이를 따른다. 위·아래 여백이 음수면(Slim (4, −5))
// 줄 밖으로 늘어난다(UE와 같다).
class ROCKS_TOOLELEMENTS_API ToolBarSeparator final : public Element {
    ROCKS_UI_ELEMENT(ToolBarSeparator, Element)

public:
    explicit ToolBarSeparator(Allocator& allocator) noexcept;

    // 두께가 음수·비유한이면 InvalidArgument다.
    Result<void> SetStyle(const ToolBarStyle& style) noexcept;
    // brush·두께·여백을 직접 준다(넘침 버튼 앞 구분선 — wrapButton 값, 없으면 툴바 값). 두께가
    // 음수·비유한이면 InvalidArgument다.
    Result<void> SetLook(const StyleBrush& brush, float thickness, Vec4 padding) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    StyleBrush brush_{};
    float thickness_ = ToolBarSeparatorThickness;
    Vec4 padding_{};
};

} // namespace rocks::ui
