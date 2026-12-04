#pragma once

#include "ColumnTable.h"

#include "../GalleryParts.h"

#include <UiFramework/Lists/HeaderRow.h>

namespace rocks::ui::gallery {

// 열 머리 목록 행이다(UE SMultiColumnTableRow — 39.2절). 칸은 열 머리의 열 자리(ColumnLayout)에
// 놓는다. 열이 숨으면 그 칸도 숨는다.
class ColumnRow final : public Element {
    ROCKS_UI_ELEMENT(ColumnRow, Element)

public:
    ColumnRow(Allocator& allocator, GalleryContext& context, const HeaderRow& header) noexcept;

    Result<void> Initialize() noexcept;
    Result<void> Bind(uint32 row) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    GalleryContext& context_;
    const HeaderRow& header_;
    SharedPtr<TextLabel> cells_[ColumnTableColumnCount];
};

} // namespace rocks::ui::gallery
