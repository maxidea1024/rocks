#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraphTools/AnimationTransitionGraph.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

namespace {

constexpr auto TransitionGraphRole = static_cast<uint32>(AnimationGraphRole::Transition);

// 문서의 노드가 적은 전이 그래프의 역할이다. 전이 노드가 아니면 nullptr이다.
const nodegraph::OwnedGraphRole* FindTransitionGraphRole(const nodegraph::GraphReadView& view,
                                                         Guid id) noexcept {
    const nodegraph::GraphNode* node = nullptr;
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        node = node != nullptr ? node : view.FindNode(graph, id);
    }

    const nodegraph::RegisteredNodeType* type =
        node != nullptr ? view.Registry().FindNodeType(view.Document().domain, node->type)
                        : nullptr;
    if (type == nullptr) {
        return nullptr;
    }

    for (const nodegraph::OwnedGraphRole& role : type->descriptor.ownedGraphs) {
        if (role.domainRole == TransitionGraphRole) {
            return &role;
        }
    }

    return nullptr;
}

} // namespace

Result<void> AppendTransitionGraph(const nodegraph::GraphReadView& view, Guid transition,
                                   nodegraph::GraphIdSource& ids,
                                   nodegraph::GraphCommandList& out) noexcept {
    const nodegraph::OwnedGraphRole* const role = FindTransitionGraphRole(view, transition);
    const nodegraph::GraphSchema* const schema = view.Registry().FindSchema(view.Document().domain);
    if (role == nullptr || schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (nodegraph::FindOwnedGraph(view.Document(), transition, TransitionGraphRole) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto graph = ids.Next();
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    if (auto added = out.AddGraph(graph.Value(), nodegraph::GraphRole::DomainDefined,
                                  TransitionGraphRole, role->title, transition);
        !added) {
        return added;
    }

    return schema->CreateDefaultNodes(nodegraph::GraphRole::DomainDefined, TransitionGraphRole,
                                      graph.Value(), ids, out);
}

} // namespace rocks
