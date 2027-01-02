#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// Solver Stack에서 끄는 솔버 하나다. 같은 rig의 목록만 받는다.
//
// 사용 예:
//   auto drag = SharedPtr<IkRigSolverDragOperation>::TryMake(allocator, shaper, rig, solver);
//   drag.Value()->SetLabel(title.Clone());
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class IkRigSolverDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(IkRigSolverDragOperation, EditorDragOperation)

public:
    IkRigSolverDragOperation(SharedPtr<ui::TextShaper> shaper, ObjectHandle rig,
                             ObjectHandle solver) noexcept
        : EditorDragOperation(Move(shaper)), rig_(rig), solver_(solver) {
    }

    ObjectHandle Rig() const noexcept {
        return rig_;
    }

    ObjectHandle Solver() const noexcept {
        return solver_;
    }

private:
    ObjectHandle rig_;
    ObjectHandle solver_;
};

} // namespace rocks::editor
