#include "ControlRigGraphCopy.h"
#include "ControlRigConversion.h"
#include "ControlRigFunctionRebase.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>

namespace rocks {

Result<ControlRigConversionResult>
ControlRigGraphCopy::Prepare(const nodegraph::Graph& from, Guid to, Span<const Guid> skipped,
                             const ControlRigFunctionRebase& rebase) noexcept {
    using Prepared = Result<ControlRigConversionResult>;
    Allocator& allocator = nodes_.GetAllocator();
    Array<const nodegraph::Graph*> graphs(allocator);
    if (auto collected = CollectControlRigGraphs(source_, from, graphs); !collected) {
        return Prepared::Failure(collected.Error());
    }

    for (const nodegraph::Graph* const graph : graphs) {
        const bool isRoot = graph == &from;
        auto id = isRoot ? Result<Guid>::Success(Guid(to)) : ids_.Next();
        if (!id) {
            return Prepared::Failure(id.Error());
        }

        if (auto added = graphs_.TryPushBack(GraphEntry{graph, id.Value(), isRoot}); !added) {
            return Prepared::Failure(added.Error());
        }

        for (const nodegraph::GraphNode& node : graph->nodes) {
            bool isSkipped = false;
            for (const Guid& each : skipped) {
                isSkipped = isSkipped || each == node.id;
            }

            if (isSkipped) {
                continue;
            }

            NodeEntry entry(allocator);
            entry.from = &node;
            entry.graph = id.Value();
            entry.sourceGraph = graph->id;
            auto rewritten = rebase.Rewrite(node, entry.properties);
            if (!rewritten) {
                return Prepared::Failure(rewritten.Error());
            }

            if (rewritten.Value() != ControlRigConversionProblem::None) {
                ControlRigConversionResult result =
                    ControlRigConversionFailure(rewritten.Value(), graph->id, node.id);
                result.at.asset = rebase.Asset();
                return Prepared::Success(result);
            }

            auto next = ids_.Next();
            if (!next) {
                return Prepared::Failure(next.Error());
            }

            entry.to = next.Value();
            if (auto added = nodes_.TryPushBack(Move(entry)); !added) {
                return Prepared::Failure(added.Error());
            }
        }
    }

    algo::Sort(nodes_.View(), [](const NodeEntry& left, const NodeEntry& right) noexcept {
        return GuidLess(left.from->id, right.from->id);
    });
    return Prepared::Success(ControlRigConversionResult());
}

usize ControlRigGraphCopy::IndexOf(Guid from) const noexcept {
    const usize at =
        algo::LowerBound(nodes_.View(), from, [](const NodeEntry& entry, Guid key) noexcept {
            return GuidLess(entry.from->id, key);
        });
    return at < nodes_.Size() && nodes_[at].from->id == from ? at : nodes_.Size();
}

Guid ControlRigGraphCopy::NodeOf(Guid from) const noexcept {
    const usize at = IndexOf(from);
    return at < nodes_.Size() ? nodes_[at].to : Guid{};
}

Result<void> ControlRigGraphCopy::SetProperties(Guid from, Array<uint8> properties) noexcept {
    const usize at = IndexOf(from);
    if (at == nodes_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodes_[at].properties = Move(properties);
    return Result<void>::Success();
}

Result<void> ControlRigGraphCopy::WriteNode(const NodeEntry& entry,
                                            nodegraph::GraphCommandList& out) noexcept {
    nodegraph::GraphNode node(out.GetAllocator());
    if (auto cloned = nodegraph::CloneGraphNode(*entry.from, node); !cloned) {
        return cloned;
    }

    node.id = entry.to;
    if (!entry.properties.IsEmpty()) {
        if (auto copied = nodegraph::CloneBytes(entry.properties, node.properties.bytes); !copied) {
            return copied;
        }
    }

    const nodegraph::GraphLayout* const layout =
        FindControlRigGraphLayout(layout_, entry.sourceGraph);
    return InsertControlRigNode(entry.graph, node, FindControlRigNodeLayout(layout, entry.from->id),
                                out);
}

Result<void> ControlRigGraphCopy::WriteGraph(const GraphEntry& entry,
                                             nodegraph::GraphCommandList& out) noexcept {
    const nodegraph::GraphLayout* const layout = FindControlRigGraphLayout(layout_, entry.from->id);
    const StringView title = layout != nullptr ? layout->title.View() : StringView("Collapsed");
    if (auto added = out.AddGraph(entry.to, nodegraph::GraphRole::Collapsed, 0, title,
                                  NodeOf(entry.from->ownerNode));
        !added) {
        return added;
    }

    return out.SetGraphBoundary(entry.to, entry.from->inputs.View(), entry.from->outputs.View());
}

Result<void> ControlRigGraphCopy::WriteComments(const GraphEntry& entry,
                                                nodegraph::GraphCommandList& out) noexcept {
    const nodegraph::GraphLayout* const layout = FindControlRigGraphLayout(layout_, entry.from->id);
    if (layout == nullptr) {
        return Result<void>::Success();
    }

    for (const nodegraph::CommentBox& comment : layout->comments) {
        nodegraph::CommentBox copy(out.GetAllocator());
        if (auto cloned = nodegraph::CloneCommentBox(comment, copy); !cloned) {
            return cloned;
        }

        auto id = ids_.Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        copy.id = id.Value();
        if (auto added = out.AddComment(entry.to, copy); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigGraphCopy::Write(nodegraph::GraphCommandList& out) noexcept {
    // 접은 노드를 넣을 때 그 그래프가 있어야 한다.
    for (const GraphEntry& entry : graphs_) {
        if (entry.isRoot) {
            continue;
        }

        if (auto written = WriteGraph(entry, out); !written) {
            return written;
        }
    }

    for (const NodeEntry& entry : nodes_) {
        if (auto written = WriteNode(entry, out); !written) {
            return written;
        }
    }

    for (const GraphEntry& entry : graphs_) {
        for (const nodegraph::GraphEdge& edge : entry.from->edges) {
            nodegraph::GraphEdge copy = edge;
            copy.fromNode = NodeOf(edge.fromNode);
            copy.toNode = NodeOf(edge.toNode);
            if (copy.fromNode == Guid{} || copy.toNode == Guid{}) {
                continue;
            }

            if (auto connected = out.InsertEdge(entry.to, copy); !connected) {
                return connected;
            }
        }

        if (auto written = WriteComments(entry, out); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
