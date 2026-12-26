#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>

namespace rocks::editor {

// Parameters 탭에서 끄는 묶음 하나다. 이름으로 가리킨다. 끄는 사이 목록이 바뀌면 놓을 때 다시
// 찾는다.
//
// 사용 예:
//   auto drag = SharedPtr<MaterialParameterGroupDragOperation>::TryMake(allocator, shaper, tab,
//                                                                       Move(name));
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class MaterialParameterGroupDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(MaterialParameterGroupDragOperation, EditorDragOperation)

public:
    MaterialParameterGroupDragOperation(SharedPtr<ui::TextShaper> shaper, const void* tab,
                                        String&& group) noexcept
        : EditorDragOperation(Move(shaper)), tab_(tab), group_(Move(group)) {
    }

    // 묶음이 든 탭을 가리는 값이다. 견주기만 한다. 다른 머티리얼의 묶음은 받지 않는다.
    const void* Tab() const noexcept {
        return tab_;
    }

    StringView Group() const noexcept {
        return group_.View();
    }

private:
    const void* tab_;
    String group_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
