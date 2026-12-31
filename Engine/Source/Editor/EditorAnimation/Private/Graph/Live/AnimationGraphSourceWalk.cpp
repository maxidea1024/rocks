#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphSourceWalk.h"

#include <Core/Containers/Span.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

Result<void> AnimationGraphSourceWalk::Build(const nodegraph::GraphReadView& view) noexcept {
    view_ = &view;
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        nodeCount_ += graph.nodes.Size();
        if (graph.role != nodegraph::GraphRole::Collapsed) {
            continue;
        }

        const auto index = static_cast<uint32>(collapsed_.Size());
        if (auto added = collapsed_.TryPushBack(
                Collapsed{.inside = &graph, .outside = nullptr, .output = {}});
            !added) {
            return added;
        }

        if (auto added = byOwner_.Insert(Guid(graph.ownerNode), uint32(index)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (collapsed_.IsEmpty()) {
        return Result<void>::Success();
    }

    const nodegraph::NodeTypeRegistry& registry = view.Registry();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (registry.IsCollapsed(node.type)) {
                if (const uint32* const owned = byOwner_.Find(node.id)) {
                    collapsed_[*owned].outside = &graph;
                }
            } else if (registry.IsGraphOutput(node.type)) {
                if (const uint32* const owned = byOwner_.Find(graph.ownerNode)) {
                    collapsed_[*owned].output = node.id;
                }
            }
        }
    }

    return Result<void>::Success();
}

AnimationGraphSourceWalk::End
AnimationGraphSourceWalk::Follow(const nodegraph::Graph& graph,
                                 const nodegraph::GraphEdge& edge) const noexcept {
    const nodegraph::NodeTypeRegistry& registry = view_->Registry();
    const nodegraph::Graph* inside = &graph;
    const nodegraph::GraphEdge* shown = &edge;
    // 고리가 없으면 한 노드를 두 번 지나지 않는다.
    for (usize step = 0; step <= nodeCount_; ++step) {
        const nodegraph::GraphNode* const node = view_->FindNode(*inside, shown->fromNode);
        if (node == nullptr) {
            return {};
        }

        const Name pin = shown->fromPin;
        if (registry.IsReroute(node->type)) {
            const Span<const nodegraph::GraphEdge> into = view_->EdgesInto(*inside, node->id);
            shown = into.IsEmpty() ? nullptr : &into[0];
        } else if (registry.IsCollapsed(node->type)) {
            const uint32* const owned = byOwner_.Find(node->id);
            inside = owned != nullptr ? collapsed_[*owned].inside : nullptr;
            shown = inside != nullptr ? FindInto(*view_, *inside, collapsed_[*owned].output, pin)
                                      : nullptr;
        } else if (registry.IsGraphInput(node->type)) {
            const Guid owner = inside->ownerNode;
            const uint32* const owned = byOwner_.Find(owner);
            inside = owned != nullptr ? collapsed_[*owned].outside : nullptr;
            shown = inside != nullptr ? FindInto(*view_, *inside, owner, pin) : nullptr;
        } else {
            return {.node = node, .pin = pin};
        }

        if (shown == nullptr) {
            return {};
        }
    }

    return {.node = nullptr, .pin = {}, .isLoop = true};
}

const nodegraph::GraphEdge* AnimationGraphSourceWalk::FindInto(const nodegraph::GraphReadView& view,
                                                               const nodegraph::Graph& graph,
                                                               Guid node, Name pin) noexcept {
    for (const nodegraph::GraphEdge& edge : view.EdgesInto(graph, node)) {
        if (edge.toPin == pin) {
            return &edge;
        }
    }

    return nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
