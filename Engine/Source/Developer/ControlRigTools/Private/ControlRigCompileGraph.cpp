#include "ControlRigCompileGraph.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

Result<void> ControlRigCompileGraph::Prepare(const nodegraph::NodeTypeRegistry& registry,
                                             Array<nodegraph::FlattenProblem>& problems) noexcept {
    const nodegraph::GraphDocument& document = document_.Document();
    view_.Emplace(document, registry);
    graph_ = view_->FindGraph(id_);
    if (graph_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    NamePool& names = registry.Names();
    nodegraph::Graph flat(allocator_);
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(document, *graph_, names, flat, owners_, problems);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    if (flattened.Value()) {
        flat_.domain = document.domain;
        flat_.mainGraph = flat.id;
        if (auto pushed = flat_.graphs.TryPushBack(Move(flat)); !pushed) {
            return pushed;
        }

        // 찾기는 정규 순서를 쓴다.
        if (auto sorted = nodegraph::CanonicalizeGraphDocument(flat_, nullptr, names, allocator_);
            !sorted) {
            return sorted;
        }

        view_.Emplace(flat_, registry);
        graph_ = &flat_.graphs[0];
        algo::Sort(owners_.View(), [](const nodegraph::FlattenedNodeOwner& left,
                                      const nodegraph::FlattenedNodeOwner& right) noexcept {
            return GuidLess(left.node, right.node);
        });
    }

    links_.Emplace(*view_, *graph_, nothingPending_, allocator_);
    return Result<void>::Success();
}

uint32 ControlRigCompileGraph::IndexOf(Guid node) const noexcept {
    const nodegraph::GraphNode* const found = view_->FindNode(*graph_, node);
    return found != nullptr ? static_cast<uint32>(found - graph_->nodes.Data()) : NoNode;
}

ControlRigSourceNode ControlRigCompileGraph::SourceOf(Guid node, Name* pin) const noexcept {
    if (const ControlRigCompileDocument::WrittenValue* const value = document_.FindValue(node)) {
        if (pin != nullptr) {
            *pin = value->pin;
        }

        return value->source;
    }

    const usize at = algo::LowerBound(owners_.View(), node,
                                      [](const nodegraph::FlattenedNodeOwner& owner,
                                         Guid key) noexcept { return GuidLess(owner.node, key); });
    const bool isFlattened = at < owners_.Size() && owners_[at].node == node;
    return {isFlattened ? owners_[at].graph : id_, node};
}

} // namespace rocks
