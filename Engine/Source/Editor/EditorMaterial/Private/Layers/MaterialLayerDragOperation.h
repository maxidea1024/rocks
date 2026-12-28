#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>

namespace rocks::editor {

// 레이어 탭에서 끄는 레이어 하나다. 레이어는 id로 가리킨다. 끄는 사이 스택이 바뀌면 놓을 때 다시
// 찾는다.
//
// 사용 예:
//   auto drag = SharedPtr<MaterialLayerDragOperation>::TryMake(allocator, shaper, stack, layerId);
//   drag.Value()->SetLabel(Text::FromValue(name));
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class MaterialLayerDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(MaterialLayerDragOperation, EditorDragOperation)

public:
    MaterialLayerDragOperation(SharedPtr<ui::TextShaper> shaper, const void* stack,
                               Guid layer) noexcept
        : EditorDragOperation(Move(shaper)), stack_(stack), layer_(layer) {
    }

    // 레이어가 든 스택을 가리는 값이다. 견주기만 한다. 다른 스택의 줄은 받지 않는다.
    const void* Stack() const noexcept {
        return stack_;
    }

    Guid Layer() const noexcept {
        return layer_;
    }

private:
    const void* stack_;
    Guid layer_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
