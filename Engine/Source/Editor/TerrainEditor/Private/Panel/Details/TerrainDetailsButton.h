#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks {

// 줄 전체에 글자 단추 하나를 왼쪽으로 둔 Inspector 줄의 칸 공장이다. row의 이름이 단추의 글이고,
// 줄이 툴팁을 단다. 누르는 동안 단추가 사라져도 press는 끝까지 간다. 오류: 할당 실패.
//
// 사용 예:
//   editor::InspectorCustomRow row;
//   row.tag = "Update";
//   row.name = Text(UpdateName);
//   auto cell = MakeTerrainDetailsButton(allocator, layout.RowUi(), row.name, Move(press));
//   row.makeWholeRow = Move(cell.Value());
Result<editor::InspectorRowFactory> MakeTerrainDetailsButton(Allocator& allocator,
                                                             const editor::InspectorRowUi& ui,
                                                             const Text& name,
                                                             Delegate<void()>&& press) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
