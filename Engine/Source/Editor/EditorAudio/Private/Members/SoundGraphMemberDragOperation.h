#pragma once

#include <Base/Guid.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// Members 탭에서 끄는 멤버 하나다(UE FMetaSoundDragAndDropMemberMenu 계열). 멤버는 그 노드 하나로
// 가리킨다. 끄는 사이 멤버가 바뀌거나 사라지면 받는 쪽이 노드를 다시 찾아 판정한다.
//
// 사용 예:
//   auto drag = SharedPtr<SoundGraphMemberDragOperation>::TryMake(allocator, shaper, asset, node);
//   drag.Value()->SetLabel(Text::FromValue(member.name.View()));
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class SoundGraphMemberDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(SoundGraphMemberDragOperation, EditorDragOperation)

public:
    SoundGraphMemberDragOperation(SharedPtr<ui::TextShaper> shaper, AssetId asset,
                                  Guid node) noexcept
        : EditorDragOperation(Move(shaper)), asset_(asset), node_(node) {
    }

    // 멤버가 있는 에셋이다. 다른 에셋의 그래프는 받지 않는다.
    AssetId Asset() const noexcept {
        return asset_;
    }

    Guid Node() const noexcept {
        return node_;
    }

private:
    AssetId asset_;
    Guid node_;
};

} // namespace rocks::editor
