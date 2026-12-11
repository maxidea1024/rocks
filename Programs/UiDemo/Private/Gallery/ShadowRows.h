#pragma once

#include "GalleryGrid.h"
#include "GalleryParts.h"

// Effects 탭 상자 그림자 묶음이다(Docs/Design/UiToolkit 45.3절 10항). 밝은 무대 위 카드로 높이
// 세 단계(ShadowElevationLow·Medium·High), 퍼짐·테마 색 glow·brush 그림자, 반투명 판 아래 원래
// 상자 안을 비우는 것(knockout)을 보인다.
namespace rocks::ui::gallery {

void AddBoxShadowRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status) noexcept;

} // namespace rocks::ui::gallery
