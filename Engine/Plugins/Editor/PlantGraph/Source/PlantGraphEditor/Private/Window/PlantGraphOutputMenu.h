#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::plant {

class PlantGraphWindow;

// Show 메뉴의 Output 절을 채운다(Docs/Design/Foliage 21.10절): 보는 노드의 출력이 여럿일 때 어느
// 것을 미리볼지 고른다. 하나뿐이거나 창이 없으면 아무것도 더하지 않는다. 오류: 문서 읽기와 할당의
// 오류.
//
// 사용 예(등록의 동적 절):
//   return FillPlantGraphOutputMenu(allocator, GraphWindowOf(*docks), menu);
Result<void> FillPlantGraphOutputMenu(Allocator& allocator,
                                      const SharedPtr<PlantGraphWindow>& window,
                                      ui::MenuBuilder& menu) noexcept;

} // namespace rocks::plant
