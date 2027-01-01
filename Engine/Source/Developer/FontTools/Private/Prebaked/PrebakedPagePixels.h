#pragma once

#include "PrebakedGlyphCells.h"
#include "PrebakedPageLayout.h"

// 페이지의 화소를 만든다(Docs/Design/Font 16.8절).
namespace rocks::prebaked_font {

// layout의 page번 페이지를 RGBA8로 out에 만든다. 마스크나 거리장은 A에 있다. settings.alphaOnly면
// RGB는 흰색이고, 아니면 글자의 색(sRGB)이다. 그림자는 글자를 오른쪽과 아래로 1 화소 옮긴 검정이고
// 글자가 그 위를 덮는다. cells와 layout.places의 수는 같다. 오류: 할당 실패.
ROCKS_FONTTOOLS_API Result<void> ComposePage(const BakeSettings& settings,
                                             Span<const GlyphCell> cells, const PageLayout& layout,
                                             usize page, Array<uint8>& out) noexcept;

} // namespace rocks::prebaked_font
