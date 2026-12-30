#pragma once

#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <GraphView/GraphHit.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

class GraphCanvas;

// 팔레트에서 끄는 노드 항목 하나다(Docs/Design/NodeGraph 11.4.13절 GD-V105 — UE
// FMaterialEditorDragDropAction). 끄는 사이 팔레트가 항목을 바꿀 수 있으므로 글을 복사해 쥔다.
// 캔버스가 받아 자리를 판정하고 노드를 만든다.
//
// 사용 예:
//   auto drag = SharedPtr<GraphActionDragOperation>::TryMake(allocator, allocator, shaper);
//   if (drag && drag.Value()->SetEntry(entry)) {
//       return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
//   }
class GraphActionDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(GraphActionDragOperation, EditorDragOperation)

public:
    GraphActionDragOperation(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphActionDragOperation() noexcept override;

    // 끌 항목을 복사하고 이름을 커서 옆에 보인다. 오류: 할당 실패.
    Result<void> SetEntry(const nodegraph::GraphActionEntry& entry) noexcept;

    // 끄는 항목이다. 글은 이 연산이 쥔다(분류와 검색어는 담지 않는다).
    const nodegraph::GraphActionEntry& Entry() const noexcept {
        return entry_;
    }

    // canvas의 pin(빈 곳이면 비었다)에 대한 마지막 판정이다. 포인터가 움직일 때마다 문서를 다시
    // 읽지 않게 쥔다. 자리가 다르면 비었다.
    Optional<ui::DragOverReply> Judged(const GraphCanvas& canvas,
                                       const Optional<GraphPinRef>& pin) const noexcept;
    void KeepJudgement(const GraphCanvas& canvas, const Optional<GraphPinRef>& pin,
                       ui::DragOverReply reply) noexcept;
    void ForgetJudgement() noexcept;

    // 이 끌기에서 처음 부를 때만 참이다(판정 실패를 자리마다 되풀이해 남기지 않는다).
    bool TakeFailureLog() noexcept {
        const bool first = !failureLogged_;
        failureLogged_ = true;
        return first;
    }

private:
    nodegraph::GraphActionEntry entry_;
    String name_;
    // 비교에만 쓴다(가리키지 않는다).
    const GraphCanvas* judgedCanvas_ = nullptr;
    Optional<GraphPinRef> judgedPin_;
    ui::DragOverReply judged_ = ui::DragOverReply::Unhandled;
    bool failureLogged_ = false;
};

} // namespace rocks::editor
