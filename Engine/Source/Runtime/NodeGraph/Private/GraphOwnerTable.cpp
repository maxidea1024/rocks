#include "GraphOwnerTable.h"

#include <Core/Algorithms.h>
#include <NodeGraph/GraphNameOrder.h>

namespace rocks::nodegraph::detail {

namespace {

bool OwnerIsZero(const Guid& id) noexcept {
    return id.high == 0 && id.low == 0;
}

// owner의 첫 항목 위치다(없으면 들어갈 위치).
usize OwnerLowerBound(Span<const GraphOwnerLink> links, const Guid& owner) noexcept {
    usize low = 0;
    usize high = links.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (CompareGuid(links[middle].owner, owner) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

} // namespace

GraphOwnerTable::GraphOwnerTable(Allocator& allocator) noexcept
    : links_(allocator), parents_(allocator) {
}

Result<void> GraphOwnerTable::Build(const GraphDocument& document) noexcept {
    document_ = &document;
    links_.Clear();
    parents_.Clear();
    if (auto resized = parents_.TryResize(document.graphs.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < document.graphs.Size(); ++index) {
        const Graph& graph = document.graphs[index];
        if (OwnerIsZero(graph.ownerNode)) {
            continue;
        }

        const GraphOwnerLink link{graph.ownerNode, graph.role, graph.domainRole,
                                  static_cast<uint32>(index)};
        if (auto pushed = links_.TryPushBack(link); !pushed) {
            return pushed;
        }
    }

    algo::Sort(links_.View(), [](const GraphOwnerLink& left, const GraphOwnerLink& right) noexcept {
        if (const int32 compared = CompareGuid(left.owner, right.owner); compared != 0) {
            return compared < 0;
        }

        if (left.role != right.role) {
            return left.role < right.role;
        }

        if (left.domainRole != right.domainRole) {
            return left.domainRole < right.domainRole;
        }

        return left.graph < right.graph;
    });

    // 주인이 있는 그래프가 없으면 노드를 훑지 않는다.
    if (!links_.IsEmpty()) {
        for (usize index = 0; index < document.graphs.Size(); ++index) {
            const Graph& graph = document.graphs[index];
            for (usize position = 0; position < graph.nodes.Size(); ++position) {
                for (const GraphOwnerLink& link : OwnedBy(graph.nodes[position].id)) {
                    Parent& parent = parents_[link.graph];
                    parent.graph = static_cast<uint32>(index);
                    parent.node = static_cast<uint32>(position);
                    parent.found = true;
                }
            }
        }
    }

    return MarkRooted();
}

Result<void> GraphOwnerTable::MarkRooted() noexcept {
    // 그래프마다 한 번만 지난다: 0 모름, 1 지금 경로, 2 끝남.
    Array<uint8> state(links_.GetAllocator());
    if (auto resized = state.TryResize(parents_.Size()); !resized) {
        return resized;
    }

    for (uint8& value : state) {
        value = 0;
    }

    Array<uint32> path(links_.GetAllocator());
    for (usize start = 0; start < parents_.Size(); ++start) {
        path.Clear();
        usize current = start;
        while (state[current] == 0) {
            state[current] = 1;
            if (auto pushed = path.TryPushBack(static_cast<uint32>(current)); !pushed) {
                return pushed;
            }

            if (!parents_[current].found) {
                parents_[current].rooted = true;
                break;
            }

            current = parents_[current].graph;
        }

        // 지금 경로에 다시 닿았으면 순환이다. 뿌리에 닿았거나 끝난 그래프면 그 결과를 따른다.
        const bool rooted = parents_[current].rooted;
        for (const uint32 index : path) {
            parents_[index].rooted = rooted;
            state[index] = 2;
        }
    }

    return Result<void>::Success();
}

Span<const GraphOwnerLink> GraphOwnerTable::OwnedBy(const Guid& owner) const noexcept {
    const Span<const GraphOwnerLink> links = links_.View();
    const usize first = OwnerLowerBound(links, owner);
    usize last = first;
    while (last < links.Size() && links[last].owner == owner) {
        ++last;
    }

    return Span<const GraphOwnerLink>(links.Data() + first, last - first);
}

usize GraphOwnerTable::ParentOf(usize graph) const noexcept {
    return parents_[graph].found ? parents_[graph].graph : IndexNone;
}

const GraphNode* GraphOwnerTable::OwnerNode(usize graph) const noexcept {
    const Parent& parent = parents_[graph];
    return parent.found ? &document_->graphs[parent.graph].nodes[parent.node] : nullptr;
}

bool GraphOwnerTable::EndsAtRoot(usize graph) const noexcept {
    return parents_[graph].rooted;
}

} // namespace rocks::nodegraph::detail
