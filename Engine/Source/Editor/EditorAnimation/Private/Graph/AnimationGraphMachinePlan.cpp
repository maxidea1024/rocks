#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMachinePlan.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraphTools/GraphLinkEnds.h>

namespace rocks::editor {

namespace animation_graph_machine_plan {

constexpr StringView DisabledField = "disabled";

// node가 가진 role 그래프다. 없으면 0이다.
Guid OwnedGraph(const nodegraph::GraphReadView& view, Guid node, AnimationGraphRole role) noexcept {
    const nodegraph::Graph* const graph =
        nodegraph::FindOwnedGraph(view.Document(), node, static_cast<uint32>(role));
    return graph != nullptr ? graph->id : Guid{};
}

Result<void> ReadTransition(const nodegraph::GraphReadView& view,
                            const AnimationGraphCatalog& catalog, const nodegraph::Graph& machine,
                            const nodegraph::GraphNode& node, Allocator& allocator,
                            AnimationGraphMachinePlan& out) noexcept {
    auto reader = OpenAnimationNodeProperties(*catalog.Find(node.type),
                                              node.properties.bytes.View(), allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    const auto disabled = reader.Value().ReadBool(DisabledField, false);
    if (!disabled) {
        return Result<void>::Failure(disabled.Error());
    }

    out.hasEnabled = out.hasEnabled || !disabled.Value();
    out.hasDisabled = out.hasDisabled || disabled.Value();

    // 이어지지 않은 전이에는 도착이 없다.
    nodegraph::GraphLinkEnds ends;
    const auto isLink = nodegraph::FindGraphLinkEnds(view, machine.id, node.id, allocator, ends);
    if (!isLink) {
        return Result<void>::Failure(isLink.Error());
    }

    const nodegraph::GraphNode* const target =
        isLink.Value() ? view.FindNode(machine, ends.target.toNode) : nullptr;
    const AnimationNodeType* const type = target != nullptr ? catalog.Find(target->type) : nullptr;
    out.entersJunction =
        out.entersJunction || (type != nullptr && type->kind == AnimationNodeKind::StateJunction);
    return Result<void>::Success();
}

} // namespace animation_graph_machine_plan

Result<void> ReadAnimationGraphMachinePlan(const nodegraph::GraphReadView& view,
                                           const AnimationGraphCatalog& catalog,
                                           AnimationNodeKind kind,
                                           Span<const AnimationGraphMemberNode> nodes,
                                           Allocator& allocator,
                                           AnimationGraphMachinePlan& out) noexcept {
    using namespace animation_graph_machine_plan;
    const bool isTransition = kind == AnimationNodeKind::StateTransition;
    const bool isOne = nodes.Size() == 1;
    if (!isTransition && (kind != AnimationNodeKind::StateAlias || !isOne)) {
        return Result<void>::Success();
    }

    for (const AnimationGraphMemberNode& place : nodes) {
        const nodegraph::Graph* const machine = view.FindGraph(place.graph);
        const nodegraph::GraphNode* const node =
            machine != nullptr ? view.FindNode(*machine, place.node) : nullptr;
        const AnimationNodeType* const type = node != nullptr ? catalog.Find(node->type) : nullptr;
        if (type == nullptr || type->kind != kind) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!isTransition) {
            return CollectAnimationAliasChoices(view, catalog, place.graph, *node, out.states);
        }

        if (auto read = ReadTransition(view, catalog, *machine, *node, allocator, out); !read) {
            return read;
        }
    }

    if (!isOne) {
        return Result<void>::Success();
    }

    const Guid transition = nodes[0].node;
    out.conditionGraph = OwnedGraph(view, transition, AnimationGraphRole::Condition);
    out.blendGraph = OwnedGraph(view, transition, AnimationGraphRole::Transition);
    return DescribeAnimationCondition(view, catalog, transition, allocator, out.condition);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
