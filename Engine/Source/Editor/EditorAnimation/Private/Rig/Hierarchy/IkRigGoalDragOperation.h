#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// Hierarchy에서 끄는 목표 하나다. 같은 rig의 본에만 놓는다.
//
// 사용 예:
//   auto drag = SharedPtr<IkRigGoalDragOperation>::TryMake(allocator, shaper, rig, goal);
//   drag.Value()->SetLabel(Text::FromValue(name));
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class IkRigGoalDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(IkRigGoalDragOperation, EditorDragOperation)

public:
    IkRigGoalDragOperation(SharedPtr<ui::TextShaper> shaper, ObjectHandle rig, Name goal) noexcept
        : EditorDragOperation(Move(shaper)), rig_(rig), goal_(goal) {
    }

    ObjectHandle Rig() const noexcept {
        return rig_;
    }

    Name Goal() const noexcept {
        return goal_;
    }

private:
    ObjectHandle rig_;
    Name goal_;
};

} // namespace rocks::editor
