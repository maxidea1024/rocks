#pragma once

#include "../GalleryParts.h"

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class OutlinerView;

// 견본 Outliner 트리의 행 원본이다(Docs/Design/UiToolkit 26.11절). 키는 모델 항목 id이고, 루트는
// World(거르기에 들 때만), 자식은 모델이 거르기·정렬한 순서다. 행은 OutlinerRow이다.
class OutlinerRowSource final : public TableRowSource {
public:
    OutlinerRowSource(OutlinerView& view, GalleryContext& context,
                      SharedPtr<TextShaper> shaper) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    void SetRowSelected(Element& row, TableItem item, bool selected) noexcept override;

private:
    OutlinerView& view_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
};

} // namespace rocks::ui::gallery
