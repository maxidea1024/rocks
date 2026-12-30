#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// Members 탭에서 끄는 파라미터 하나다. 줄의 키로 가리킨다. 키는 그 창의 목록에서만 뜻이 있어 에셋을
// 함께 둔다. 끄는 사이 파라미터가 바뀌거나 사라지면 받는 쪽이 키로 다시 찾아 판정한다.
//
// 사용 예:
//   auto drag = SharedPtr<AnimationGraphMemberDragOperation>::TryMake(allocator, shaper, asset,
//   key); drag.Value()->SetLabel(Text::FromValue(member.name.View())); return
//   ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class AnimationGraphMemberDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(AnimationGraphMemberDragOperation, EditorDragOperation)

public:
    AnimationGraphMemberDragOperation(SharedPtr<ui::TextShaper> shaper, AssetId asset,
                                      uint64 key) noexcept
        : EditorDragOperation(Move(shaper)), asset_(asset), key_(key) {
    }

    // 파라미터가 있는 에셋이다. 다른 에셋의 창은 받지 않는다.
    AssetId Asset() const noexcept {
        return asset_;
    }

    uint64 Key() const noexcept {
        return key_;
    }

private:
    AssetId asset_;
    uint64 key_;
};

} // namespace rocks::editor
