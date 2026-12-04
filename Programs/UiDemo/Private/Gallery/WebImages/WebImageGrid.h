#pragma once

#include "../GalleryParts.h"

namespace rocks::ui::gallery {

class WebImageRows;

// 웹 이미지 견본 격자를 만든다(TileView + 세로 ScrollBar — 보이는 칸만 배치한다). rows는 격자가
// 살아 있는 동안 남아야 하며 격자의 TileView를 rows->viewport로 기록한다. 할당 실패는 그 오류다.
//
// 사용 예:
//   auto grid = MakeWebImageGrid(context, rows);
//   if (!grid) { return Result<void>::Failure(grid.Error()); }
Result<SharedPtr<Element>> MakeWebImageGrid(GalleryContext& context,
                                            const SharedPtr<WebImageRows>& rows) noexcept;

} // namespace rocks::ui::gallery
