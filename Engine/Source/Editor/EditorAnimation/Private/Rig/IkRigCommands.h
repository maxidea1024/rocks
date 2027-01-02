#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigActions;

// IK Rig 편집기의 명령(EditorAnimation/IkRigEditorIds.h)을 셋에 더한다. 기본 단축키는 없다(UE
// FIKRigCommands와 같다).
Result<void> DefineIkRigCommands(ui::CommandSet& set) noexcept;

// 창의 명령 목록이다. actions가 사라지거나 Release한 뒤에는 꺼진다. 오류: set이나 actions가 null
// InvalidArgument, 할당 실패.
Result<SharedPtr<ui::CommandList>>
MakeIkRigCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                     const ui::BindingManager& bindings,
                     const SharedPtr<IkRigActions>& actions) noexcept;

} // namespace rocks::editor
