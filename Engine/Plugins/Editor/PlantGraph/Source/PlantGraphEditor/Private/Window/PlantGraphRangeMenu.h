#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::plant {

class PlantEditorWindow;

// 색의 범위를 적는 칸 둘과 Automatic Range를 메뉴에 더한다(Docs/Design/Foliage 21.8절). 칠하는 값이
// 없으면 아무것도 더하지 않는다. 메뉴가 window보다 오래 열려 있어도 된다. 오류: 할당 실패.
Result<void> FillPlantGraphRangeMenu(Allocator& allocator,
                                     const SharedPtr<PlantEditorWindow>& window,
                                     ui::MenuBuilder& menu) noexcept;

} // namespace rocks::plant
