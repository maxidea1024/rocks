#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 단축키 표의 명령 행이다(Docs/Design/UiToolkit 34.7절 — 접근성 ListItem, 이름은 명령 이름 Text라
// 질의 때 그 창의 언어로 풀린다). 안의
// 가로 줄([이름][주 chord][보조 chord][되돌리기])을 그대로 놓는다.
class CommandBindingRow final : public Element {
    ROCKS_UI_ELEMENT(CommandBindingRow, Element)

public:
    explicit CommandBindingRow(Allocator& allocator) noexcept;

    // 한 번만 부른다(두 번째는 AlreadyExists, content가 비면 InvalidArgument).
    Result<void> Initialize(const Text& label, const SharedPtr<Element>& content) noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Text label_;
    SharedPtr<Element> content_;
};

} // namespace rocks::ui
