#include "GraphCommentLayer.h"
#include "GraphWireLayer.h"

#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>

// 관련 없는 노드와 주석을 흐리게 그린다(Docs/Design/MaterialEditor 13.3절 MED60).
namespace rocks::editor {

Result<void> GraphCanvas::SetFadedItems(Span<const Guid> nodes,
                                        Span<const Guid> comments) noexcept {
    HashSet<Guid> next(allocator_);
    if (auto reserved = next.Reserve(nodes.Size() + comments.Size()); !reserved) {
        return reserved;
    }

    const Span<const Guid> lists[] = {nodes, comments};
    for (const Span<const Guid>& list : lists) {
        for (const Guid& item : list) {
            if (auto added = next.Add(Guid(item)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    const HashSet<Guid> before = Move(fadedItems_);
    fadedItems_ = Move(next);
    bool changed = false;
    nodes_.ForEach([&](const Guid& id, NodeEntry& entry) noexcept {
        if (entry.element.Get() == nullptr) {
            return;
        }

        // 돌지 않는 노드처럼 다른 까닭으로 이미 흐리면 투명도는 그대로여도 연결선의 색은 바뀐다.
        if (before.Contains(id) == IsFaded(id)) {
            return;
        }

        changed = true;
        ApplyNodeOpacity(id, entry);
        MarkLooksStale(id);
    });
    if (changed && wireLayer_.Get() != nullptr) {
        // 노드를 다시 만들 차례면 그때 모두 다시 정한다.
        UpdateWireLooks();
        wireLayer_->InvalidatePaint();
    }

    MarkArrowLooksStale();
    ApplyCommentFade();
    return Result<void>::Success();
}

void GraphCanvas::ApplyCommentFade() noexcept {
    for (usize index = 0; index < CommentElementCount(); ++index) {
        GraphCommentElement& comment = *commentLayer_->CommentAt(index);
        (void)comment.SetRenderOpacity(IsFaded(comment.CommentId()) ? GraphFadedOpacity : 1.0f);
    }
}

} // namespace rocks::editor
