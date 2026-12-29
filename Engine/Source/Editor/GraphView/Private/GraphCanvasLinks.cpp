#include "GraphArrowLayer.h"
#include "GraphNodeLayer.h"
#include "GraphViewLog.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphVisualRegistry.h>
#include <NodeGraphTools/GraphArrange.h>

// 연결 노드의 자리와 화살표다(Docs/Design/NodeGraph 11.4.23절 GD-V169–GD-V172).

namespace rocks::editor {

bool GraphCanvas::IsLinkNode(Guid node) const noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    return element != nullptr && element->Content().form == GraphNodeForm::Link;
}

const GraphArrowLayer* GraphCanvas::ArrowLayer() const noexcept {
    return arrowLayer_.Get();
}

bool GraphCanvas::IsArrowEdge(const nodegraph::GraphEdge& edge) const noexcept {
    return IsLinkNode(edge.fromNode) || IsLinkNode(edge.toNode) ||
           (BorderNode(edge.fromNode) != nullptr && BorderNode(edge.toNode) != nullptr);
}

usize GraphCanvas::PlacedSelectionCount() const noexcept {
    usize count = 0;
    for (const Guid& node : selection_) {
        count += IsLinkNode(node) ? 0 : 1;
    }

    return count;
}

Result<void> GraphCanvas::CollectPlacedSelection(const nodegraph::Graph& graph,
                                                 Array<Guid>& out) const noexcept {
    Array<Guid> all(allocator_);
    if (auto collected = CollectSelectedInGraph(graph, all); !collected) {
        return collected;
    }

    out.Clear();
    for (const Guid& node : all) {
        if (IsLinkNode(node)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(node); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void>
GraphCanvas::AppendLinkedArrangeLinks(const nodegraph::Graph& graph, Span<const Guid> ids,
                                      Array<nodegraph::ArrangeLink>& out) const noexcept {
    HashSet<Guid> members(allocator_);
    for (const Guid& id : ids) {
        if (auto added = members.Add(Guid(id)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 연결 노드마다 들어오는 간선은 하나뿐이다.
    HashMap<Guid, Guid> sources(allocator_);
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (!IsLinkNode(edge.toNode)) {
            continue;
        }

        if (auto inserted = sources.InsertOrAssign(Guid(edge.toNode), Guid(edge.fromNode));
            !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    const auto middle = [this](const Guid& node) noexcept {
        const GraphNodeElement* element = FindNodeElement(node);
        return element != nullptr ? element->Layout().size.y * 0.5f : 0.0f;
    };
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        const Guid* from = IsLinkNode(edge.fromNode) ? sources.Find(edge.fromNode) : nullptr;
        if (from == nullptr || *from == edge.toNode || !members.Contains(*from) ||
            !members.Contains(edge.toNode)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(
                nodegraph::ArrangeLink{*from, middle(*from), edge.toNode, middle(edge.toNode)});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::BuildArrows() noexcept {
    arrowLayer_->ClearArrows();
    // 노드 층의 차례(id 순)로 훑어 같은 문서면 같은 차례다.
    for (usize index = 0; index < nodeLayer_->NodeCount(); ++index) {
        const GraphNodeContent& content = nodeLayer_->NodeAt(index)->Content();
        if (content.form == GraphNodeForm::Box) {
            continue;
        }

        const NodeEntry* entry = nodes_.Find(content.node);
        if (entry == nullptr) {
            continue;
        }

        if (content.form == GraphNodeForm::Link) {
            // 꼴을 정할 때 두 간선을 확인했다.
            if (entry->edgesIn.IsEmpty() || entry->edgesOut.IsEmpty()) {
                continue;
            }

            GraphPlacedLink link;
            link.node = content.node;
            link.order = content.presentation.order;
            if (auto added = arrowLayer_->AddLink(
                    entry->edgesIn[0].fromNode, entry->edgesOut[0].toNode, link,
                    content.disabled || content.presentation.translucent);
                !added) {
                return added;
            }

            continue;
        }

        for (const nodegraph::GraphEdge& edge : entry->edgesOut) {
            if (BorderNode(edge.toNode) == nullptr) {
                continue;
            }

            if (auto added = arrowLayer_->AddEdge(edge.fromNode, edge.toNode); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void GraphCanvas::PlaceArrow(GraphArrowEntry& arrow) noexcept {
    ++arrowLayer_->placeCount;
    const Optional<Box2<float>> from = NodeBounds(arrow.from);
    const Optional<Box2<float>> to = NodeBounds(arrow.to);
    arrow.placed = from && to;
    if (!arrow.placed) {
        return;
    }

    for (GraphPlacedLink& link : arrow.links) {
        const GraphNodeElement* element = FindNodeElement(link.node);
        link.size = element != nullptr ? element->Layout().size : Vec2{};
    }

    arrow.path = ComputeGraphArrowPath(*from, *to);
    arrow.shape = ComputeGraphArrowShape(arrow.path);
    PlaceGraphLinks(arrow.path, arrow.links.View());
    for (const GraphPlacedLink& link : arrow.links) {
        if (NodeEntry* entry = nodes_.Find(link.node)) {
            entry->element->SetGraphPosition(link.position);
            entry->element->SetLinkDirection(arrow.path.direction);
        }
    }
}

void GraphCanvas::PlaceLinks() noexcept {
    if (arrowLayer_.Get() == nullptr || nodeLayer_.Get() == nullptr) {
        return;
    }

    if (arrowsStale_ || !arrowLayer_->Arrows().IsEmpty()) {
        // 움직인 노드는 연결선도 다시 놓아야 한다. 여기서 옮긴 연결 노드는 뒤의 PlaceWires가
        // 가져간다.
        HashSet<Guid> moved(allocator_);
        bool all = arrowsStale_;
        nodeLayer_->DrainChanged([&](const Guid& node) noexcept {
            MarkWiresStale(node);
            // 담지 못하면 모두 움직인 것으로 본다.
            all = all || !moved.Add(Guid(node));
        });
        if (arrowsStale_) {
            if (auto built = BuildArrows(); !built) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not build its arrows ({Error}); it tries again "
                             "on the next arrange",
                             ErrorCodeName(built.Error()));
                arrowLayer_->ClearArrows();
                return;
            }

            arrowsStale_ = false;
            arrowLooksStale_ = true;
        }

        bool placed = false;
        for (GraphArrowEntry& arrow : arrowLayer_->Arrows()) {
            bool touched = all || moved.Contains(arrow.from) || moved.Contains(arrow.to);
            // 연결 노드의 크기가 바뀌어도 줄이 달라진다.
            for (usize index = 0; !touched && index < arrow.links.Size(); ++index) {
                touched = moved.Contains(arrow.links[index].node);
            }

            if (touched) {
                PlaceArrow(arrow);
                placed = true;
            }
        }

        if (placed) {
            arrowLayer_->InvalidatePaint();
        }
    }

    if (arrowLooksStale_) {
        UpdateArrowLooks();
    }
}

void GraphCanvas::MarkArrowLooksStale() noexcept {
    if (arrowLayer_.Get() == nullptr) {
        return;
    }

    // 화살표도 함께 올린 노드도 없는 그래프에서는 할 일이 없다.
    const GraphNodeElement* hovered = hoveredNode_ ? FindNodeElement(*hoveredNode_) : nullptr;
    const bool shaped = hovered != nullptr && hovered->Content().form != GraphNodeForm::Box;
    if (arrowLayer_->Arrows().IsEmpty() && relatedNodes_.IsEmpty() && !shaped) {
        return;
    }

    arrowLooksStale_ = true;
    InvalidateArrangement();
}

void GraphCanvas::CollectRelatedToHover() noexcept {
    relatedNodes_.Clear();
    const GraphNodeElement* hovered = hoveredNode_ ? FindNodeElement(*hoveredNode_) : nullptr;
    if (hovered == nullptr || hovered->Content().form == GraphNodeForm::Box || !pinPresenter_ ||
        model_.Get() == nullptr) {
        return;
    }

    auto read = model_->Read();
    if (!read) {
        return;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(graph_);
    const nodegraph::GraphNode* node =
        graph != nullptr ? view.FindNode(*graph, *hoveredNode_) : nullptr;
    if (node == nullptr) {
        return;
    }

    if (auto collected = pinPresenter_->CollectRelatedNodes(view, *node, relatedNodes_);
        !collected) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not find the nodes related to {Node} ({Error})",
                     *hoveredNode_, ErrorCodeName(collected.Error()));
        relatedNodes_.Clear();
    }
}

void GraphCanvas::UpdateArrowLooks() noexcept {
    arrowLooksStale_ = false;
    const auto showRelated = [this](bool shown) noexcept {
        for (const Guid& node : relatedNodes_) {
            NodeEntry* entry = nodes_.Find(node);
            if (entry != nullptr && !(hoveredNode_ == Optional<Guid>(node))) {
                entry->element->SetHovered(shown);
            }
        }
    };
    showRelated(false);
    CollectRelatedToHover();
    showRelated(true);

    // 올린 것에 닿은 화살표가 있을 때만 다른 화살표를 어둡게 한다.
    bool any = false;
    bool overLink = false;
    for (GraphArrowEntry& arrow : arrowLayer_->Arrows()) {
        const bool leaves = hoveredNode_ && arrow.from == *hoveredNode_;
        bool over = false;
        bool selected = false;
        for (const GraphPlacedLink& link : arrow.links) {
            const bool own = hoveredNode_ && link.node == *hoveredNode_;
            over = over || own;
            selected = selected || ShownSelected(link.node);
            if (NodeEntry* entry = nodes_.Find(link.node)) {
                entry->element->SetLinkLit(own || leaves);
            }
        }

        arrow.emphasized = leaves || over;
        arrow.lit = arrow.emphasized || selected;
        arrow.faded = IsFaded(arrow.from) || IsFaded(arrow.to);
        arrow.activity = ArrowActivity(arrow);
        any = any || arrow.emphasized;
        overLink = overLink || over;
    }

    arrowLayer_->SetEmphasis(any ? hoveredNode_ : Optional<Guid>(), overLink,
                             Visuals().HoverDeemphasisDarkFraction(nodesDomain_));
}

bool GraphCanvas::PlaceArrowPreview() noexcept {
    if (arrowLayer_.Get() == nullptr || connectPins_.IsEmpty() ||
        BorderNode(connectPins_[0].node) == nullptr) {
        return false;
    }

    // 놓을 수 있는 노드 위면 그 상자, 아니면 포인터다.
    bool allowed = false;
    for (const nodegraph::ConnectCheck& check : connectChecks_) {
        allowed = allowed || check.Allowed();
    }

    const Vec2 cursor = view_.PanelToGraph(connectCursor_);
    const Optional<Box2<float>> target =
        allowed && connectTarget_ ? NodeBounds(connectTarget_->node) : Optional<Box2<float>>();
    const Box2<float> other = target ? *target : Box2<float>(cursor, cursor);
    Array<GraphArrowPath> paths(allocator_);
    Result<void> placed = Result<void>::Success();
    for (const GraphPinRef& pin : connectPins_) {
        const Optional<Box2<float>> own = NodeBounds(pin.node);
        if (!own || !placed) {
            continue;
        }

        const bool output = pin.direction == nodegraph::PinDirection::Output;
        placed = paths.TryPushBack(output ? ComputeGraphArrowPath(*own, other)
                                          : ComputeGraphArrowPath(other, *own));
    }

    if (placed) {
        placed = arrowLayer_->SetPreviews(paths.View());
    }

    if (!placed) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not place its connection preview ({Error})",
                     ErrorCodeName(placed.Error()));
    }

    return true;
}

} // namespace rocks::editor
