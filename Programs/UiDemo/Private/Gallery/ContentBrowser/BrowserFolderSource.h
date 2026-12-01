#pragma once

#include "../GalleryParts.h"

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui::gallery {

class BrowserView;

// 원본 패널 폴더 트리의 행 원본이다(Docs/Design/UiToolkit 26.12절). 루트는 "All", 자식은 폴더만
// 이름 순이다. 키는 모델 항목 id다.
class BrowserFolderSource final : public TableRowSource {
public:
    BrowserFolderSource(BrowserView& view, GalleryContext& context) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    void SetRowSelected(Element& row, TableItem item, bool selected) noexcept override;

private:
    BrowserView& view_;
    GalleryContext& context_;
};

} // namespace rocks::ui::gallery
