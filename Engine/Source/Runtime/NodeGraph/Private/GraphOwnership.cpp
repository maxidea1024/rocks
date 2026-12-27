#include <NodeGraph/GraphOwnership.h>

#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 노드가 가진 하위 그래프 도우미다(Docs/Design/NodeGraph 10.2절).
namespace rocks::nodegraph {

namespace {

bool OwnershipHasNode(const Graph& graph, const Guid& id) noexcept {
    usize low = 0;
    usize high = graph.nodes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (CompareGuid(graph.nodes[middle].id, id) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < graph.nodes.Size() && graph.nodes[low].id == id;
}

// type이 새 노드와 함께 만드는 하위 그래프를 적었는지다.
bool OwnershipCreatesGraphs(const RegisteredNodeType& type) noexcept {
    for (const OwnedGraphRole& role : type.descriptor.ownedGraphs) {
        if (role.createWithNode) {
            return true;
        }
    }

    return false;
}

} // namespace

const Graph* FindOwnedGraph(const GraphDocument& document, Guid node, uint32 domainRole) noexcept {
    for (const Graph& graph : document.graphs) {
        if (graph.role == GraphRole::DomainDefined && graph.domainRole == domainRole &&
            graph.ownerNode == node) {
            return &graph;
        }
    }

    return nullptr;
}

const Graph* FindOwnerGraph(const GraphDocument& document, const Graph& graph) noexcept {
    if (graph.ownerNode.high == 0 && graph.ownerNode.low == 0) {
        return nullptr;
    }

    for (const Graph& candidate : document.graphs) {
        if (OwnershipHasNode(candidate, graph.ownerNode)) {
            return &candidate;
        }
    }

    return nullptr;
}

const Graph* FindContextGraph(const GraphDocument& document, const Graph& graph) noexcept {
    const Graph* current = &graph;
    // 깊이는 그래프 수를 넘지 않는다(문서가 GI16을 지키지 않아도 끝난다).
    for (usize step = 0; step <= document.graphs.Size(); ++step) {
        if (current == nullptr || current->role != GraphRole::Collapsed) {
            return current;
        }

        current = FindOwnerGraph(document, *current);
    }

    return nullptr;
}

Result<void> AppendOwnedGraphs(const GraphReadView& view, NodeTypeId type, Guid node,
                               GraphIdSource& ids, GraphCommandList& out) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    const Name domain = view.Document().domain;
    const RegisteredNodeType* registered = registry.FindNodeType(domain, type);
    if (registered == nullptr) {
        return Result<void>::Success();
    }

    const GraphSchema* schema = registry.FindSchema(domain);
    for (const OwnedGraphRole& role : registered->descriptor.ownedGraphs) {
        if (!role.createWithNode) {
            continue;
        }

        auto graph = ids.Next();
        if (!graph) {
            return Result<void>::Failure(graph.Error());
        }

        if (auto added = out.AddGraph(graph.Value(), GraphRole::DomainDefined, role.domainRole,
                                      role.title, node);
            !added) {
            return added;
        }

        if (schema == nullptr) {
            continue;
        }

        const usize first = out.Size();
        if (auto created = schema->CreateDefaultNodes(GraphRole::DomainDefined, role.domainRole,
                                                      graph.Value(), ids, out);
            !created) {
            return created;
        }

        // 기본 노드는 하위 그래프를 갖지 않는다(한 층만 만든다).
        const Span<const GraphCommand> commands = out.View();
        for (usize index = first; index < commands.Size(); ++index) {
            const GraphCommand& command = commands[index];
            if (command.kind != GraphCommandKind::AddNode &&
                command.kind != GraphCommandKind::InsertNode) {
                continue;
            }

            const RegisteredNodeType* created =
                registry.FindNodeType(domain, command.nodeData.type);
            if (created != nullptr && OwnershipCreatesGraphs(*created)) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }
    }

    return Result<void>::Success();
}

bool HasOwnedGraphRole(const NodeTypeDescriptor& descriptor, uint32 domainRole) noexcept {
    for (const OwnedGraphRole& role : descriptor.ownedGraphs) {
        if (role.domainRole == domainRole) {
            return true;
        }
    }

    return false;
}

bool CanOwnGraph(const NodeTypeRegistry& registry, DomainId domain, const GraphNode& owner,
                 const Graph& graph) noexcept {
    if (graph.role == GraphRole::Collapsed) {
        return registry.IsCollapsed(owner.type);
    }

    if (graph.role != GraphRole::DomainDefined) {
        return false;
    }

    const RegisteredNodeType* type = registry.FindNodeType(domain, owner.type);
    if (type == nullptr) {
        return true;
    }

    // 공통 종류는 도메인 그래프를 갖지 않는다(ownedGraphs가 비어 있다). migration 전 노드는 옛
    // 버전의 역할을 모른다.
    return owner.typeSchemaVersion < type->descriptor.schemaVersion ||
           HasOwnedGraphRole(type->descriptor, graph.domainRole);
}

bool IsValidBoundaryPin(Span<const GraphBoundaryPin> inputs, Span<const GraphBoundaryPin> outputs,
                        usize position) noexcept {
    const auto at = [&inputs, &outputs](usize index) noexcept -> const GraphBoundaryPin& {
        return index < inputs.Size() ? inputs[index] : outputs[index - inputs.Size()];
    };

    const GraphBoundaryPin& pin = at(position);
    if (pin.key == Name() || !pin.type.IsValid() || pin.maxEdges < 1 ||
        (pin.kind != PinKind::Data && pin.kind != PinKind::Flow)) {
        return false;
    }

    for (usize other = 0; other < position; ++other) {
        if (at(other).key == pin.key) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::nodegraph
