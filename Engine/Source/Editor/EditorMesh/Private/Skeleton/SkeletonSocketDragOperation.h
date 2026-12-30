#pragma once

#include "SkeletonState.h"

#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Skeleton 트리에서 소켓 하나를 끄는 연산이다(Docs/Design/MeshEditor 17.7절 4 — UE
// FSocketDragDropOp). 장식은 소켓의 이름과 놓을 곳 판정이다. 다른 창의 트리가 받지 않도록 시작한
// 창의 상태를 쥔다. UI 스레드 전용이다.
//
// 사용 예(행의 OnDragOver):
//   auto* drag = ui::DragOperationCast<SkeletonSocketDragOperation>(event.operation.Get());
//   if (drag == nullptr || &drag->State() != &state) { return ui::DragOverReply::Unhandled; }
class SkeletonSocketDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(SkeletonSocketDragOperation, EditorDragOperation)

public:
    // state는 null이 아니다. label은 소켓의 이름이다.
    SkeletonSocketDragOperation(SharedPtr<ui::TextShaper> shaper, SharedPtr<SkeletonState> state,
                                const SkeletonItemRef& socket, Text label) noexcept;
    ~SkeletonSocketDragOperation() noexcept override;

    const SkeletonState& State() const noexcept {
        return *state_;
    }

    const SkeletonItemRef& Socket() const noexcept {
        return socket_;
    }

private:
    SharedPtr<SkeletonState> state_;
    SkeletonItemRef socket_{};
};

} // namespace rocks::editor
