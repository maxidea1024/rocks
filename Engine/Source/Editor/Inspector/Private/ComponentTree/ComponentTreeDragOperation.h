#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 컴포넌트 끌어 부모 바꾸기 연산이다(Docs/Design/RocksStrata 47.6.1절 10 — UE
// FSubobjectRowDragDropOp): 끄는 컴포넌트들을 쥔다. 장식 글과 판정 아이콘은 바탕이 한다.
//
// 사용 예(ComponentTreeView):
//   auto operation = SharedPtr<ComponentTreeDragOperation>::TryMake(allocator, allocator, shaper);
//   (void)operation.Value()->Initialize(picked, name.Clone());
//   return ui::PointerReply{.handled = true, .beginDrag = operation.Value()};
//
// 수명: Application이 끌기 동안 쥔다. handle은 복사한다(끄는 사이 사라진 것은 판정이 거부한다).
class ComponentTreeDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(ComponentTreeDragOperation, EditorDragOperation)

public:
    ComponentTreeDragOperation(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ComponentTreeDragOperation() noexcept override;

    // 컴포넌트(하나 이상)와 장식 글을 둔다. 오류: 비었으면 InvalidArgument, 두 번 부르면
    // AlreadyExists, 할당 실패.
    Result<void> Initialize(Span<const ObjectHandle> components, Text label) noexcept;

    Span<const ObjectHandle> Components() const noexcept {
        return components_.View();
    }

private:
    Array<ObjectHandle> components_;
};

} // namespace rocks::editor
