#pragma once

#include <Core/Result.h>

namespace rocks {
class Allocator;
} // namespace rocks

namespace rocks::ui {
class CommandList;
} // namespace rocks::ui

namespace rocks::editor {

class EditorWorldSource;

// "LevelEditor" 셋의 선택 명령(36장 36.3절 18)과 보이기 명령(44.4.2절 5)을 list에 매핑한다. 대상은
// 부를 때마다 session의 열린 레벨이고(없으면 꺼짐), 실패는 Warning이다. Outliner와 레벨 viewport가
// 같은 키를 받는다(UE GetGlobalLevelEditorActions를 둘이 함께 쓰는 것과 같다). allocator와
// session은 list보다 오래 산다. 오류: ui::CommandList::Map의 것.
//
// 사용 예:
//   auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *levelSet, bindings);
//   if (auto mapped = MapLevelCommands(*list.Value(), allocator, source); !mapped) { ... }
Result<void> MapLevelCommands(ui::CommandList& list, Allocator& allocator,
                              EditorWorldSource& source) noexcept;

// 셸 Generic 셋의 Select All을 list에 매핑한다(수명·오류는 MapLevelCommands와 같다).
Result<void> MapLevelSelectAllCommand(ui::CommandList& list, Allocator& allocator,
                                      EditorWorldSource& source) noexcept;

// 셸 Generic 셋의 Undo와 Redo를 list에 매핑한다. source가 보는 World의 기록을 되돌린다(수명·오류는
// MapLevelCommands와 같다).
Result<void> MapLevelHistoryCommands(ui::CommandList& list, EditorWorldSource& source) noexcept;

} // namespace rocks::editor
