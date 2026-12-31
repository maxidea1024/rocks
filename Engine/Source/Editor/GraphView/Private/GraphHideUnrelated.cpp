#include "GraphLayoutLookup.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphHideUnrelated.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphTraversal.h>

// 관련 없는 노드 흐리게 하기다(Docs/Design/MaterialEditor 13.3절 MED59·MED61).
namespace rocks::editor {

namespace {

// ids 가운데 known에 없는 것을 known과 out에 더한다.
Result<void> AddUnique(Span<const Guid> ids, HashSet<Guid>& known, Array<Guid>& out) noexcept {
    for (const Guid& id : ids) {
        if (known.Contains(id)) {
            continue;
        }

        if (auto added = known.Add(Guid(id)); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = out.TryPushBack(id); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool ContainsPoint(const nodegraph::CommentBox& comment, Vec2 point) noexcept {
    const Vec2 end = comment.position + comment.size;
    return point.x >= comment.position.x && point.y >= comment.position.y && point.x <= end.x &&
           point.y <= end.y;
}

} // namespace

GraphHideUnrelated::GraphHideUnrelated(Allocator& allocator) noexcept
    : allocator_(allocator), alwaysClear_(allocator), seen_(allocator), chosen_(allocator) {
}

GraphHideUnrelated::~GraphHideUnrelated() noexcept {
    Stop();
}

Result<void> GraphHideUnrelated::Start(const SharedPtr<GraphCanvas>& canvas,
                                       Span<const Name> alwaysClear) noexcept {
    if (model_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!canvas || !canvas->Model()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    alwaysClear_.Clear();
    if (auto copied = alwaysClear_.TryAppend(alwaysClear); !copied) {
        return copied;
    }

    if (auto listening = canvas->Model()->AddListener(*this); !listening) {
        return listening;
    }

    model_ = canvas->Model();
    canvas_ = WeakPtr<GraphCanvas>(canvas);
    isStale_ = true;
    return Result<void>::Success();
}

void GraphHideUnrelated::Stop() noexcept {
    if (!model_) {
        return;
    }

    model_->RemoveListener(*this);
    model_.Reset();
    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        (void)canvas->SetFadedItems({}, {});
    }

    canvas_ = {};
}

void GraphHideUnrelated::SetHiding(bool isHiding) noexcept {
    if (isHiding == isHiding_) {
        return;
    }

    isHiding_ = isHiding;
    isStale_ = true;
    isFirst_ = isHiding;
    if (!isHiding) {
        isLocked_ = false;
        focusesChain_ = false;
        selectsRelated_ = false;
        wantsSelection_ = false;
        isWidened_ = false;
    }
}

void GraphHideUnrelated::SetLocked(bool isLocked) noexcept {
    // 끄면 그동안 바뀐 선택과 그래프로 다시 계산한다.
    isStale_ = isStale_ || (isLocked_ && !isLocked);
    isLocked_ = isLocked;
}

void GraphHideUnrelated::SetFocusesChain(bool focusesChain) noexcept {
    if (focusesChain == focusesChain_) {
        return;
    }

    focusesChain_ = focusesChain;
    isStale_ = true;
}

void GraphHideUnrelated::SetSelectsRelated(bool selectsRelated) noexcept {
    if (selectsRelated == selectsRelated_) {
        return;
    }

    selectsRelated_ = selectsRelated;
    wantsSelection_ = selectsRelated;
}

void GraphHideUnrelated::OnModelChanged(const nodegraph::GraphChangeBatch& batch,
                                        bool own) noexcept {
    (void)batch;
    (void)own;
    isStale_ = true;
}

void GraphHideUnrelated::OnModelClosed() noexcept {
    // 닫힌 모델은 읽을 수 없다. 구독은 Stop이 끊는다.
    isStale_ = false;
}

bool GraphHideUnrelated::IsAlwaysClear(Name type) const noexcept {
    for (const Name& clear : alwaysClear_) {
        if (clear == type) {
            return true;
        }
    }

    return false;
}

bool GraphHideUnrelated::SelectionChanged(const GraphCanvas& canvas) const noexcept {
    if (!(canvas.Graph() == seenGraph_) || canvas.Selection().Count() != seen_.Size()) {
        return true;
    }

    usize index = 0;
    for (const Guid& id : canvas.Selection()) {
        if (!(seen_[index] == id)) {
            return true;
        }

        ++index;
    }

    return false;
}

Result<void> GraphHideUnrelated::RememberSelection(const GraphCanvas& canvas,
                                                   Array<Guid>& out) const noexcept {
    out.Clear();
    for (const Guid& id : canvas.Selection()) {
        if (auto pushed = out.TryPushBack(id); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphHideUnrelated::Compute(const GraphCanvas& canvas, Span<const Guid> selected,
                                         Array<Guid>& related, Array<Guid>& fadedNodes,
                                         Array<Guid>& fadedComments) const noexcept {
    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::Graph* graph = read.Value().View().FindGraph(canvas.Graph());
    if (graph == nullptr) {
        return Result<void>::Success();
    }

    Array<Guid> stops(allocator_);
    HashSet<Guid> clear(allocator_);
    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (!IsAlwaysClear(node.type)) {
            continue;
        }

        const Guid id[] = {node.id};
        if (auto added = AddUnique(id, clear, stops); !added) {
            return added;
        }
    }

    HashSet<Guid> known(allocator_);
    for (const Guid& id : selected) {
        const Guid one[] = {id};
        if (clear.Contains(id) || read.Value().View().FindNode(*graph, id) == nullptr) {
            continue;
        }

        if (auto added = AddUnique(one, known, related); !added) {
            return added;
        }
    }

    if (related.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Guid> downstream(allocator_);
    Array<Guid> upstream(allocator_);
    if (auto walked = nodegraph::CollectConnectedNodes(*graph, related.View(),
                                                       nodegraph::PinDirection::Output, true,
                                                       allocator_, downstream, stops.View());
        !walked) {
        return walked;
    }

    // Focus Whole Chain은 출력 쪽에서 닿은 노드에서도 입력 쪽으로 간다.
    Array<Guid> starts(allocator_);
    if (auto copied = starts.TryAppend(related.View()); !copied) {
        return copied;
    }

    if (focusesChain_) {
        if (auto copied = starts.TryAppend(downstream.View()); !copied) {
            return copied;
        }
    }

    if (auto walked =
            nodegraph::CollectConnectedNodes(*graph, starts.View(), nodegraph::PinDirection::Input,
                                             true, allocator_, upstream, stops.View());
        !walked) {
        return walked;
    }

    const Span<const Guid> reached[] = {downstream.View(), upstream.View()};
    for (const Span<const Guid>& nodes : reached) {
        for (const Guid& id : nodes) {
            const Guid one[] = {id};
            if (clear.Contains(id)) {
                continue;
            }

            if (auto added = AddUnique(one, known, related); !added) {
                return added;
            }
        }
    }

    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (known.Contains(node.id) || clear.Contains(node.id)) {
            continue;
        }

        if (auto pushed = fadedNodes.TryPushBack(node.id); !pushed) {
            return pushed;
        }
    }

    const nodegraph::GraphLayout* layout = FindGraphLayout(read.Value().Layout(), graph->id);
    if (layout == nullptr) {
        return Result<void>::Success();
    }

    for (const nodegraph::CommentBox& comment : layout->comments) {
        bool holdsRelated = false;
        for (const nodegraph::NodeLayout& node : layout->nodes) {
            // 연결 노드에 적힌 자리는 보이는 자리가 아니다.
            if (known.Contains(node.node) && !canvas.IsLinkNode(node.node) &&
                ContainsPoint(comment, node.position)) {
                holdsRelated = true;
                break;
            }
        }

        if (holdsRelated) {
            continue;
        }

        if (auto pushed = fadedComments.TryPushBack(comment.id); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphHideUnrelated::Refresh(GraphCanvas& canvas) noexcept {
    const bool selectionChanged = SelectionChanged(canvas);
    const bool widens = focusesChain_ && selectsRelated_;
    // 넓힌 선택이 그대로면 처음에 고른 것에서 다시 센다.
    if (selectionChanged || !isWidened_ || !widens) {
        isWidened_ = false;
        if (auto kept = RememberSelection(canvas, chosen_); !kept) {
            return kept;
        }
    }

    const bool holds = HoldsFaded();
    if (holds && !widens) {
        return Result<void>::Success();
    }

    Array<Guid> related(allocator_);
    Array<Guid> fadedNodes(allocator_);
    Array<Guid> fadedComments(allocator_);
    if (auto computed = Compute(canvas, chosen_.View(), related, fadedNodes, fadedComments);
        !computed) {
        return computed;
    }

    if (!holds) {
        if (auto faded = canvas.SetFadedItems(fadedNodes.View(), fadedComments.View()); !faded) {
            return faded;
        }

        isFirst_ = false;
    }

    if (widens && !related.IsEmpty()) {
        // 고른 순서를 지키고 결과 노드도 고른 채 둔다.
        Array<Guid> selected(allocator_);
        HashSet<Guid> known(allocator_);
        const Span<const Guid> parts[] = {chosen_.View(), related.View()};
        for (const Span<const Guid>& part : parts) {
            if (auto added = AddUnique(part, known, selected); !added) {
                return added;
            }
        }

        canvas.SelectNodesKeepingComments(selected.View());
        isWidened_ = true;
    }

    return Result<void>::Success();
}

void GraphHideUnrelated::Update() noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!model_ || !canvas || canvas->EditBusy()) {
        return;
    }

    if (!isHiding_) {
        if (isStale_) {
            isStale_ = false;
            (void)canvas->SetFadedItems({}, {});
        }

        return;
    }

    // 잠근 동안에는 선택을 넓히는 일만 한다.
    const bool selectionChanged = SelectionChanged(*canvas);
    const bool recomputes = (isStale_ && !HoldsFaded()) || selectionChanged || wantsSelection_;
    if (!recomputes) {
        return;
    }

    isStale_ = isStale_ && HoldsFaded();
    wantsSelection_ = false;
    if (auto refreshed = Refresh(*canvas); !refreshed) {
        Log::Warning(LogGraphView, "The unrelated graph nodes could not be faded ({Error})",
                     ErrorCodeName(refreshed.Error()));
    }

    seenGraph_ = canvas->Graph();
    if (auto kept = RememberSelection(*canvas, seen_); !kept) {
        Log::Warning(LogGraphView, "The graph selection could not be remembered ({Error})",
                     ErrorCodeName(kept.Error()));
    }
}

} // namespace rocks::editor
