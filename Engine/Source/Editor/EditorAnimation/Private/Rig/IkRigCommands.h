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
class IkRigPreview;

// IK Rig 편집기의 명령(EditorAnimation/IkRigEditorIds.h)과 재생·스켈레톤 보기의 명령을 셋에 더한다.
// rig의 명령에는 기본 단축키가 없다(UE FIKRigCommands와 같다).
Result<void> DefineIkRigCommands(ui::CommandSet& set, Allocator& allocator) noexcept;

// 창의 명령 목록이다. actions나 preview가 사라지거나 Release한 뒤에는 꺼진다. 오류: set, actions,
// preview 가운데 null이 있음 InvalidArgument, 할당 실패.
Result<SharedPtr<ui::CommandList>>
MakeIkRigCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                     const ui::BindingManager& bindings, const SharedPtr<IkRigActions>& actions,
                     const SharedPtr<IkRigPreview>& preview) noexcept;

} // namespace rocks::editor
