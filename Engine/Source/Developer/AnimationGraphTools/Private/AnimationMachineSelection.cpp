#include "AnimationNodeNames.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/Nodes/AnimationTransitionMode.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationMachineSelection.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraphTools/GraphLinkEnds.h>

namespace rocks {

namespace animation_machine_selection {

// 전이 하나의 속성을 보고 out에 더한다. 읽을 수 없으면 더하지 않는다. 컴파일이 진단한다.
Result<void> ReadTransition(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                            Allocator& allocator, bool isOnly,
                            AnimationMachineSelection& out) noexcept {
    auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator);
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(reader.Error())
                                                        : Result<void>::Success();
    }

    const auto disabled = reader.Value().ReadBool(AnimationTransitionDisabledField, false);
    out.hasEnabled = out.hasEnabled || (disabled && !disabled.Value());
    out.hasDisabled = out.hasDisabled || (disabled && disabled.Value());

    const auto mode = reader.Value().ReadInteger(
        AnimationTransitionModeField, static_cast<int64>(AnimationTransitionMode::Standard));
    if (isOnly && mode && mode.Value() == static_cast<int64>(AnimationTransitionMode::Custom)) {
        out.blendTransition = node.id;
    }

    return Result<void>::Success();
}

} // namespace animation_machine_selection

Result<void> ReadAnimationMachineSelection(const nodegraph::GraphReadView& view,
                                           const AnimationGraphCatalog& catalog, Guid graph,
                                           Span<const Guid> nodes, Allocator& allocator,
                                           AnimationMachineSelection& out) noexcept {
    out = {};
    const nodegraph::Graph* const machine = view.FindGraph(graph);
    if (machine == nullptr || nodes.IsEmpty()) {
        return Result<void>::Success();
    }

    AnimationMachineSelection read;
    read.isStates = true;
    read.isTransitions = true;
    read.isReversible = true;
    for (const Guid& id : nodes) {
        const nodegraph::GraphNode* const node = view.FindNode(*machine, id);
        const AnimationNodeType* const type = node != nullptr ? catalog.Find(node->type) : nullptr;
        read.isStates = read.isStates && type != nullptr && type->kind == AnimationNodeKind::State;
        read.isTransitions = read.isTransitions && type != nullptr &&
                             type->kind == AnimationNodeKind::StateTransition;
        if (!read.isStates && !read.isTransitions) {
            return Result<void>::Success();
        }

        if (!read.isTransitions) {
            continue;
        }

        if (auto transition = animation_machine_selection::ReadTransition(*node, *type, allocator,
                                                                          nodes.Size() == 1, read);
            !transition) {
            return transition;
        }

        nodegraph::GraphLinkEnds ends;
        const auto isLink = nodegraph::FindGraphLinkEnds(view, graph, id, allocator, ends);
        if (!isLink) {
            return Result<void>::Failure(isLink.Error());
        }

        read.isReversible = read.isReversible && isLink.Value();
    }

    read.isReversible = read.isReversible && read.isTransitions;
    if (!(read.blendTransition == Guid{})) {
        const nodegraph::Graph* const blend =
            nodegraph::FindOwnedGraph(view.Document(), read.blendTransition,
                                      static_cast<uint32>(AnimationGraphRole::Transition));
        read.blendGraph = blend != nullptr ? blend->id : Guid{};
    }

    out = read;
    return Result<void>::Success();
}

} // namespace rocks
