#pragma once

#include <ToolElements/PropertyGrid/PropertyGrid.h>

namespace rocks::ui {

// 격자가 TreeView에 주는 행 원본이다(Docs/Design/UiToolkit 35.2절): 거른 계층(PropertyGrid::Node의
// children — 검색·보기 설정·고급 펼침을 적용한 것)을 그대로 보이고, 행 종류(범주·속성·고급)마다
// 다른 Element를 만든다. 행을 반납할 때 안에 초점이 있으면 지운다(UE ClearKeyboardFocusIfWithin).
class PropertyGrid::RowSource final : public TableRowSource {
public:
    explicit RowSource(PropertyGrid& grid) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    uint32 RowKind(const TableItem& item) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<SharedPtr<Element>> CreateRowOfKind(uint32 kind, Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    void ReleaseRow(Element& row, TableItem item) noexcept override;

private:
    PropertyGrid& grid_;
};

} // namespace rocks::ui
