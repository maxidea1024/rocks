#include "GraphFragmentIndex.h"

#include <Core/Algorithms.h>
#include <NodeGraph/GraphNameOrder.h>

namespace rocks::nodegraph {
namespace {

// 정렬하고 이웃을 비교해 겹치는 id가 있는지 본다.
bool HasRepeatedId(Array<Guid>& ids) noexcept {
    algo::Sort(ids.View(), [](const Guid& left, const Guid& right) noexcept {
        return CompareGuid(left, right) < 0;
    });
    for (usize index = 1; index < ids.Size(); ++index) {
        if (ids[index] == ids[index - 1]) {
            return true;
        }
    }

    return false;
}

Result<void> AppendCommentIds(Span<const CommentBox> comments, Array<Guid>& out) noexcept {
    for (const CommentBox& comment : comments) {
        if (auto added = out.TryPushBack(comment.id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendSpots(Span<const GraphFragmentNode> nodes, uint32 graph,
                         Array<FragmentNodeSpot>& out) noexcept {
    for (usize index = 0; index < nodes.Size(); ++index) {
        const FragmentNodeSpot spot{nodes[index].node.id, graph, static_cast<uint32>(index)};
        if (auto added = out.TryPushBack(spot); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

StringView FragmentFaultMessage(FragmentFault fault) noexcept {
    switch (fault) {
    case FragmentFault::None:
        break;
    case FragmentFault::DuplicateId:
        return "node, graph or comment ids repeat in the fragment";
    case FragmentFault::UnreachableGraph:
        return "a fragment graph is not owned by a copied node";
    }

    return StringView();
}

Result<void> FragmentIndex::Build(const GraphFragment& fragment) noexcept {
    fault_ = FragmentFault::None;
    spots_.Clear();
    owners_.Clear();
    order_.Clear();
    Allocator& allocator = spots_.GetAllocator();
    Array<Guid> graphIds(allocator);
    Array<Guid> commentIds(allocator);
    if (auto added = AppendSpots(fragment.nodes.View(), FragmentRoot, spots_); !added) {
        return added;
    }

    if (auto added = AppendCommentIds(fragment.comments.View(), commentIds); !added) {
        return added;
    }

    for (usize index = 0; index < fragment.graphs.Size(); ++index) {
        const GraphFragmentGraph& graph = fragment.graphs[index];
        if (auto added = AppendSpots(graph.nodes.View(), static_cast<uint32>(index + 1), spots_);
            !added) {
            return added;
        }

        if (auto added = AppendCommentIds(graph.comments.View(), commentIds); !added) {
            return added;
        }

        if (auto added = graphIds.TryPushBack(graph.id); !added) {
            return added;
        }
    }

    algo::Sort(spots_.View(),
               [](const FragmentNodeSpot& left, const FragmentNodeSpot& right) noexcept {
                   return CompareGuid(left.id, right.id) < 0;
               });
    bool repeated = HasRepeatedId(graphIds) || HasRepeatedId(commentIds);
    for (usize index = 1; index < spots_.Size(); ++index) {
        repeated = repeated || spots_[index].id == spots_[index - 1].id;
    }

    if (repeated) {
        fault_ = FragmentFault::DuplicateId;
        return Result<void>::Success();
    }

    // 주인의 자리를 적고, 주인이 있는 그래프가 순서에 든 그래프부터 늘어놓는다. 끝까지 들지 못한
    // 그래프는 고른 노드에서 닿지 않는다(주인이 없거나 순환).
    const usize graphCount = fragment.graphs.Size() + 1;
    if (auto resized = owners_.TryResize(graphCount); !resized) {
        return resized;
    }

    // 그래프마다 그 노드가 주인인 그래프들이다: (주인 그래프, 그래프) 쌍을 주인 그래프 순으로 둔다.
    struct Child {
        uint32 parent = 0;
        uint32 graph = 0;
    };

    Array<Child> children(allocator);
    for (usize index = 1; index < graphCount; ++index) {
        const FragmentNodeSpot* owner = Find(fragment.graphs[index - 1].ownerNode);
        if (owner == nullptr) {
            fault_ = FragmentFault::UnreachableGraph;
            return Result<void>::Success();
        }

        owners_[index] = static_cast<usize>(owner - spots_.Data());
        if (auto added = children.TryPushBack(Child{owner->graph, static_cast<uint32>(index)});
            !added) {
            return added;
        }
    }

    algo::Sort(children.View(), [](const Child& left, const Child& right) noexcept {
        return left.parent != right.parent ? left.parent < right.parent : left.graph < right.graph;
    });
    const auto appendChildren = [this, &children](uint32 parent) noexcept -> Result<void> {
        usize at = algo::LowerBound(
            children.View(), parent,
            [](const Child& child, uint32 value) noexcept { return child.parent < value; });
        for (; at < children.Size() && children[at].parent == parent; ++at) {
            if (auto added = order_.TryPushBack(children[at].graph); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };

    if (auto added = appendChildren(FragmentRoot); !added) {
        return added;
    }

    for (usize next = 0; next < order_.Size(); ++next) {
        if (auto added = appendChildren(order_[next]); !added) {
            return added;
        }
    }

    if (order_.Size() != fragment.graphs.Size()) {
        fault_ = FragmentFault::UnreachableGraph;
    }

    return Result<void>::Success();
}

const FragmentNodeSpot* FragmentIndex::Find(Guid id) const noexcept {
    const Span<const FragmentNodeSpot> spots = spots_.View();
    const usize at =
        algo::LowerBound(spots, id, [](const FragmentNodeSpot& spot, const Guid& value) noexcept {
            return CompareGuid(spot.id, value) < 0;
        });
    return at < spots.Size() && spots[at].id == id ? spots.Data() + at : nullptr;
}

} // namespace rocks::nodegraph
