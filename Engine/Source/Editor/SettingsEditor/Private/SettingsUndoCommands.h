#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class Allocator;

} // namespace rocks

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class SettingsSession;

// 세션 편집 기록을 하나 되돌린다·다시 한다. 할 것이 없으면 아무것도 하지 않고, 실패는 Warning이다.
void UndoSettings(SettingsSession& session) noexcept;
void RedoSettings(SettingsSession& session) noexcept;

// Generic Undo·Redo를 세션 기록에 잇는 범위 명령 목록이다(31장 세부 13·17). 켜짐은 늘 참이다 —
// 설정 기록이 비어도 키를 먹어 다른 기록부로 넘기지 않는다. commands가 null이거나 Generic 명령
// 집합이 없으면 Warning을 남기고 null을 준다. session은 목록보다 오래 산다. 오류: 할당·잇기 실패.
Result<SharedPtr<ui::CommandList>>
MakeSettingsUndoCommands(Allocator& allocator, SettingsSession& session,
                         const EditorCommands* commands) noexcept;

} // namespace rocks::editor
