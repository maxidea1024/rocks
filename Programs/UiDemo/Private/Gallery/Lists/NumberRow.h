#pragma once

#include "../GalleryParts.h"

#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui::gallery {

// Lists 탭 숫자 행 높이다.
inline constexpr float NumberRowHeight = 22.0f;
// 타일 폭이다(UE STileView 기본 ItemWidth 128 대신 숫자 칸에 맞춘 값).
inline constexpr float NumberTileWidth = 64.0f;

// 숫자 하나를 보이는 행이다(UE STableRow + STextBlock — 39.2절). 트리 행은 펼침 화살표(들여쓰기·선
// — UE STableRow가 트리에서 SExpanderArrow를 둔다)를 앞에 둔다.
class NumberRow final : public Element {
    ROCKS_UI_ELEMENT(NumberRow, Element)

public:
    NumberRow(Allocator& allocator, GalleryContext& context, bool tree) noexcept;

    Result<void> Initialize() noexcept;
    Result<void> Bind(TableItem item, int32 value) noexcept;
    uint64 Key() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    GalleryContext& context_;
    bool tree_;
    SharedPtr<ExpanderArrow> expander_;
    SharedPtr<TextLabel> label_;
    uint64 key_ = 0;
};

} // namespace rocks::ui::gallery
