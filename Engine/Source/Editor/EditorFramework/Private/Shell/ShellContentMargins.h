#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class Element;
class SideDrawerArea;

} // namespace rocks::ui

namespace rocks::editor {

// 편집기 창의 툴바·내용·상태 표시줄 사이 여백이다(Docs/Design/RocksStrata 44장 — UE
// SLevelEditor·SStandaloneAssetEditorToolkitHost). 툴바 아래에 2, 내용 둘레에 (4, 2, 4, 2), 상태
// 표시줄 위에 2라, 탭 줄 위와 상태 표시줄 위에 바탕색 줄이 4씩 보인다.
//
// 내용을 side에 넣고, side를 담을 요소를 낸다. 옆 서랍은 UE처럼 내용 둘레 여백 밖에 있어 창
// 가장자리에 붙는다. 서랍 층은 낸 요소 위에 겹치므로 상태 표시줄 위 끝까지 내려온다. 오류는 요소
// 만들기의 것이다.
//
// 사용 예:
//   auto placed = PlaceShellContent(allocator, area, side);
//   if (placed) { added = cell->TryAddSlot(placed.Value(), ShellDrawerCellContentLayer); }
Result<SharedPtr<ui::Element>>
PlaceShellContent(Allocator& allocator, const SharedPtr<ui::Element>& content,
                  const SharedPtr<ui::SideDrawerArea>& side) noexcept;

} // namespace rocks::editor
