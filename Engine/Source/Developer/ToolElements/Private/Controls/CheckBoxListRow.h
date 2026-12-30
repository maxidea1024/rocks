#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class CheckBox;
class HeaderRow;

// 체크 목록의 행이다(UE CheckBoxList::SItemPair — Docs/Design/UiToolkit 41.3절 a3b). 체크 상자는
// 첫 열 자리 가운데, 항목 요소는 둘째 열 자리에 놓는다(열 머리 ColumnLayout). 항목 요소는 묶인
// 동안만 이 행의 자식이다(목록이 행을 다시 쓴다).
class CheckBoxListRow final : public Element {
    ROCKS_UI_ELEMENT(CheckBoxListRow, Element)

public:
    // header는 행보다 오래 살아야 한다(체크 목록이 둘 다 쥔다).
    CheckBoxListRow(Allocator& allocator, const HeaderRow& header) noexcept;
    ~CheckBoxListRow() noexcept override;

    // 한 번만 부른다(AlreadyExists). 할당 실패는 그 오류다.
    Result<void> Initialize() noexcept;
    // 항목 요소를 둔다(앞 항목은 뗀다). 요소가 다른 체크 목록 행에 있으면 거기서 떼고 붙인다(행이
    // 아닌 부모는 InvalidArgument). 빈 요소는 InvalidArgument다.
    Result<void> Bind(const SharedPtr<Element>& item) noexcept;
    // 항목 요소를 뗀다(행 반납).
    void Unbind() noexcept;
    CheckBox& Check() const noexcept;
    Element* Item() const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    const HeaderRow& header_;
    SharedPtr<CheckBox> check_;
    SharedPtr<Element> item_;
};

} // namespace rocks::ui
