#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class FontText;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 트리 루트 하나의 자식 수다(루트 + 자식 = 루트마다 10행).
inline constexpr uint32 BudgetTreeChildren = 9;

// 예산 장면의 목록·트리 원본이다(Docs/Design/UiToolkit 50.2절 VirtualList·Editor). 행은 "Item <키>"
// 글자 TextLabel 하나다. 목록이면 루트 items개, 트리면 루트 items / 10개에 루트마다 자식 9개(모두
// 펼치면 items행)다. 키는 루트 (번호 + 1) × 16, 자식은 루트 키 + 1–9다.
//
// 수명: allocator·font는 원본보다 오래 산다.
class BudgetRowSource final : public TableRowSource {
public:
    BudgetRowSource(Allocator& allocator, FontText& font, uint32 items, bool tree) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;

private:
    Allocator& allocator_;
    FontText& font_;
    uint32 roots_ = 0;
    bool tree_ = false;
};

} // namespace rocks::ui::budget
