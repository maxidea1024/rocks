#pragma once

#include "ColumnTable.h"

#include "../GalleryParts.h"

#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui::gallery {

// 열 머리 목록의 행 원본이다(39.2절 — 보이는 순서는 ColumnTable 정렬).
class ColumnSource final : public TableRowSource {
public:
    ColumnSource(const ColumnTable& table, GalleryContext& context,
                 const HeaderRow& header) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;

private:
    const ColumnTable& table_;
    GalleryContext& context_;
    const HeaderRow& header_;
};

} // namespace rocks::ui::gallery
