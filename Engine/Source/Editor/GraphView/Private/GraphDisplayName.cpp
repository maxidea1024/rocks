#include <GraphView/GraphDisplayName.h>

#include <GraphView/GraphPinPresenter.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 화면에 보일 노드와 그래프의 이름이다(Docs/Design/NodeGraph 11.4.20절 GD-V156).
namespace rocks::editor {

namespace {

// graph에 붙은 이름이다(배치가 없으면 비었다).
StringView StoredGraphTitle(const nodegraph::GraphDocumentLayout& layout, Guid graph) noexcept {
    for (const nodegraph::GraphLayout& entry : layout.graphs) {
        if (entry.graph == graph) {
            return entry.title.View();
        }
    }

    return {};
}

} // namespace

Result<void> ReadGraphNodeDisplayName(const nodegraph::GraphReadView& view,
                                      const nodegraph::GraphNode& node,
                                      const GraphPinPresenter* presenter, Allocator& allocator,
                                      String& out) noexcept {
    out.Clear();
    nodegraph::GraphNodeTitle title(allocator);
    if (auto read = nodegraph::ReadGraphNodeTitle(view, node, allocator, title); !read) {
        return read;
    }

    // 자리 노드는 처리기에 묻지 않는다(노드 그림과 같다).
    if (presenter != nullptr &&
        view.Registry().FindNodeType(view.Document().domain, node.type) != nullptr) {
        if (auto adjusted = presenter->AdjustTitle(view, node, title); !adjusted) {
            return adjusted;
        }
    }

    return out.TryAssign(title.name.View());
}

const nodegraph::Graph* FindCollapsedGraph(const nodegraph::GraphReadView& view,
                                           const nodegraph::GraphNode& node) noexcept {
    if (!view.Registry().IsCollapsed(node.type)) {
        return nullptr;
    }

    for (const nodegraph::Graph& graph : view.Document().graphs) {
        if (graph.role == nodegraph::GraphRole::Collapsed && graph.ownerNode == node.id) {
            return &graph;
        }
    }

    return nullptr;
}

StringView ReadCollapsedGraphTitle(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphDocumentLayout& layout,
                                   const nodegraph::GraphNode& node) noexcept {
    const nodegraph::Graph* const graph = FindCollapsedGraph(view, node);
    return graph != nullptr ? StoredGraphTitle(layout, graph->id) : StringView();
}

Result<void> ReadGraphDisplayName(const nodegraph::GraphReadView& view,
                                  const nodegraph::GraphDocumentLayout& layout,
                                  const nodegraph::Graph& graph, const GraphPinPresenter* presenter,
                                  Allocator& allocator, String& out) noexcept {
    out.Clear();
    if (graph.id == view.Document().mainGraph) {
        return Result<void>::Success();
    }

    const StringView stored = StoredGraphTitle(layout, graph.id);
    const nodegraph::Graph* parent = nodegraph::FindOwnerGraph(view.Document(), graph);
    const nodegraph::GraphNode* owner =
        parent != nullptr ? view.FindNode(*parent, graph.ownerNode) : nullptr;
    if (owner == nullptr) {
        return out.TryAssign(stored);
    }

    // 노드와 함께 만든 그래프의 이름은 역할의 이름이라 어느 것인지 알 수 없다.
    const nodegraph::RegisteredNodeType* type =
        view.Registry().FindNodeType(view.Document().domain, owner->type);
    StringView role;
    if (type != nullptr && graph.role == nodegraph::GraphRole::DomainDefined) {
        for (const nodegraph::OwnedGraphRole& candidate : type->descriptor.ownedGraphs) {
            if (candidate.domainRole == graph.domainRole) {
                role = candidate.title;
            }
        }
    }

    if (!stored.IsEmpty() && !(stored == role)) {
        return out.TryAssign(stored);
    }

    auto named = ReadGraphNodeDisplayName(view, *owner, presenter, allocator, out);
    if (named && !role.IsEmpty() && type->descriptor.ownedGraphs.Size() > 1) {
        named = out.TryAppend(" (");
        if (named) {
            named = out.TryAppend(role);
        }

        if (named) {
            named = out.TryAppend(")");
        }
    }

    return named;
}

} // namespace rocks::editor
