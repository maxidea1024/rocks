#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputMappingRowPlace.h"

#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>

namespace rocks::editor {

// 매핑 화면에서 끄는 줄 하나다(InputMappingRow). 놓을 때 그 자리로 옮긴다.
//
// 사용 예:
//   auto drag = SharedPtr<InputMappingDragOperation>::TryMake(allocator, shaper, owner, place);
//   drag.Value()->SetLabel(name.Clone());
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class InputMappingDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(InputMappingDragOperation, EditorDragOperation)

public:
    InputMappingDragOperation(SharedPtr<ui::TextShaper> shaper, const void* owner,
                              const InputMappingRowPlace& place) noexcept
        : EditorDragOperation(Move(shaper)), owner_(owner), place_(place) {
    }

    // 줄이 든 화면을 가리는 값이다. 견주기만 한다. 다른 화면의 줄은 받지 않는다.
    const void* Owner() const noexcept {
        return owner_;
    }

    const InputMappingRowPlace& Place() const noexcept {
        return place_;
    }

private:
    const void* owner_;
    InputMappingRowPlace place_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
