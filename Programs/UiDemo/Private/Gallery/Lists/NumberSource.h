#pragma once

#include "NumberItems.h"

#include "../GalleryParts.h"

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui::gallery {

// Lists 탭 목록·타일·트리의 행 원본이다(39.2절). 세 보기가 같은 NumberItems를 본다. 트리 원본은
// 항목마다 자식 하나(값 99)를 둔다(UE OnGetChildren).
class NumberSource final : public TableRowSource {
public:
    NumberSource(const NumberItems& items, GalleryContext& context, bool tree) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;

private:
    const NumberItems& items_;
    GalleryContext& context_;
    bool tree_;
};

} // namespace rocks::ui::gallery
