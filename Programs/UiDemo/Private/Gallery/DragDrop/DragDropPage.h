#pragma once

#include "../GalleryGrid.h"
#include "DragDropSample.h"

#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Colors/ColorThemeBar.h>
#include <ToolElements/Colors/ColorThemeStore.h>

// 끌어 놓기 탭이다(Docs/Design/UiToolkit 16.2·29.6절 — Rocks 추가). 행: 색 칩(끌기·Ctrl 복사·문턱
// 전 클릭, Reset), 놓을 곳(색만·모두 — 받음·거부 테두리, 장식 아이콘), 순서 바꾸기 목록(끼울 자리
// 선, Alt+위·아래), 테마 막대(자체 견본 저장소 — 끌어 옮기기·밖에 놓아 지우기·Escape 되돌리기),
// 상태 글자.
namespace rocks::ui::gallery {

struct DragDropPage {
    SharedPtr<Element> root;
    UniquePtr<GalleryGrid> grid;
    // 테마 막대 견본 저장소다(사용자 테마를 건드리지 않는다 — 막대보다 오래 산다).
    UniquePtr<ColorThemeStore> themes;
    SharedPtr<DragDropSample> sample;
    SharedPtr<ColorThemeBar> themeBar;
};

Result<DragDropPage> BuildDragDropPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
