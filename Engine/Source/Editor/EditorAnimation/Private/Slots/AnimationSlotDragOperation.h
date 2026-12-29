#pragma once

#include "AnimationSlotTreeItem.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 슬롯 나무에서 끄는 슬롯 하나다. 같은 스켈레톤을 보이는 나무만 받는다. 두 편집기 창이 같은
// 스켈레톤을 보이면 그 사이에서도 끌 수 있다.
//
// 사용 예:
//   auto drag = SharedPtr<AnimationSlotDragOperation>::TryMake(allocator, shaper, skeleton, item);
//   drag.Value()->SetLabel(Move(name));
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class AnimationSlotDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(AnimationSlotDragOperation, EditorDragOperation)

public:
    AnimationSlotDragOperation(SharedPtr<ui::TextShaper> shaper, ObjectHandle skeleton,
                               const AnimationSlotTreeItem& item) noexcept
        : EditorDragOperation(Move(shaper)), skeleton_(skeleton), item_(item) {
    }

    ObjectHandle Skeleton() const noexcept {
        return skeleton_;
    }

    const AnimationSlotTreeItem& Item() const noexcept {
        return item_;
    }

private:
    ObjectHandle skeleton_;
    AnimationSlotTreeItem item_;
};

} // namespace rocks::editor
