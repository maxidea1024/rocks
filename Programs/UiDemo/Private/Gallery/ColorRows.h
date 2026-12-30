#pragma once

#include "GalleryGrid.h"

// 위젯 탭 "Color" 묶음이다(Docs/Design/UiToolkit 25.12절 — UE 갤러리에 없는 색 선택 부품).
// 견본(알파 표시 모드 넷·HDR·sRGB 끔), 색 막대(R·H·A 가로, V 세로), 색상환·스펙트럼·사각형, 인라인
// 선택기, 선택기 버튼(테마 막대·스포이드), 정해진 색 콤보를 행마다 둔다.
namespace rocks::ui::gallery {

void AddColorRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status) noexcept;

} // namespace rocks::ui::gallery
