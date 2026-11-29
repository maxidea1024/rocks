#pragma once

#include "GalleryGrid.h"

// 위젯 탭 "Color" 묶음이다(Docs/Design/UiToolkit 25.12절 — UE 갤러리에 없는 색 선택 부품).
// 견본(알파 표시 모드 넷·HDR·sRGB 끔)과 색 막대(R·H·A 가로, V 세로)를 행마다 둔다.
// 색상환·선택기·콤보는 다음 단계(UW4p2–p6)에서 더한다.
namespace rocks::ui::gallery {

void AddColorRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status) noexcept;

} // namespace rocks::ui::gallery
