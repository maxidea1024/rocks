#include "MergeCollapsedGraphs.h"

#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::material::detail {

namespace {

// 접힌 노드 node가 가리키는 하위 그래프다(없으면 nullptr).
const nodegraph::Graph* FindCollapsedGraph(const nodegraph::GraphDocument& document,
                                           Guid node) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.role == nodegraph::GraphRole::Collapsed && graph.ownerNode == node) {
            return &graph;
        }
    }

    return nullptr;
}

} // namespace

Result<bool> MergeCollapsedGraphs(const nodegraph::GraphDocument& document,
                                  const nodegraph::Graph& main, NamePool& names,
                                  nodegraph::Graph& out) noexcept {
    auto collapsedName = names.TryFind(nodegraph::CollapsedNodeTypeName);
    if (!collapsedName) {
        return Result<bool>::Success(false);
    }

    const Name collapsed = collapsedName.Value();
    bool hasCollapsed = false;
    for (const nodegraph::GraphNode& node : main.nodes) {
        hasCollapsed = hasCollapsed || node.type == collapsed;
    }

    if (!hasCollapsed) {
        return Result<bool>::Success(false);
    }

    auto inputName = names.TryFind(nodegraph::GraphInputNodeTypeName);
    auto outputName = names.TryFind(nodegraph::GraphOutputNodeTypeName);
    const Name inputType = inputName ? inputName.Value() : Name();
    const Name outputType = outputName ? outputName.Value() : Name();
    out.id = main.id;
    // 하위 그래프는 저마다 접힌 노드 하나가 가리키므로 차례는 그래프 수를 넘지 않는다. 손상 문서가
    // 돌면 거기서 멈춘다.
    Array<const nodegraph::Graph*> pending(out.nodes.GetAllocator());
    if (auto added = pending.TryPushBack(&main); !added) {
        return Result<bool>::Failure(added.Error());
    }

    for (usize at = 0; at < pending.Size() && at < document.graphs.Size(); ++at) {
        for (const nodegraph::GraphNode& node : pending[at]->nodes) {
            const nodegraph::Graph* inside =
                node.type == collapsed ? FindCollapsedGraph(document, node.id) : nullptr;
            if (inside != nullptr) {
                if (auto added = pending.TryPushBack(inside); !added) {
                    return Result<bool>::Failure(added.Error());
                }

                continue;
            }

            if (at != 0 && (node.type == inputType || node.type == outputType)) {
                continue;
            }

            nodegraph::GraphNode copy(out.nodes.GetAllocator());
            auto cloned = nodegraph::CloneGraphNode(node, copy);
            if (cloned) {
                cloned = out.nodes.TryPushBack(Move(copy));
            }

            if (!cloned) {
                return Result<bool>::Failure(cloned.Error());
            }
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::material::detail
