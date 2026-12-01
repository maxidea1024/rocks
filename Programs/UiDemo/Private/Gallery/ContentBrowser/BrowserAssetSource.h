#pragma once

#include "BrowserViewMode.h"

#include "../GalleryParts.h"

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class BrowserView;

// 자산 보기의 행 원본이다(Docs/Design/UiToolkit 26.12절 — D7 행 재사용). 항목은 본체가 모은 지금
// 목록(BrowserView::Shown)이고, 행은 보기 방식(타일·목록)의 BrowserAssetRow다.
class BrowserAssetSource final : public TableRowSource {
public:
    BrowserAssetSource(BrowserView& view, GalleryContext& context, SharedPtr<TextShaper> shaper,
                       BrowserViewMode mode) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    void SetRowSelected(Element& row, TableItem item, bool selected) noexcept override;

private:
    BrowserView& view_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    BrowserViewMode mode_;
};

} // namespace rocks::ui::gallery
