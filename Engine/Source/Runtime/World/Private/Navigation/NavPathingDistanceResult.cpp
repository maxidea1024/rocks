// 경로 거리 검색 결과다(Docs/Design/Navigation 3.7절 ND54).
#include <World/Navigation/NavPathingDistanceResult.h>

#include <Core/Algorithms.h>

namespace rocks {

const NavPathingDistanceNode* NavPathingDistanceResult::Find(NavPolyRef poly) const noexcept {
    if (poly == InvalidNavPolyRef) {
        return nullptr;
    }

    usize low = 0;
    usize high = sorted_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const NavPathingDistanceNode& node = nodes_[sorted_[middle]];
        if (node.poly < poly) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < sorted_.Size() && nodes_[sorted_[low]].poly == poly) {
        return &nodes_[sorted_[low]];
    }

    return nullptr;
}

void NavPathingDistanceResult::Reset() noexcept {
    nodes_.Clear();
    sorted_.Clear();
    outOfNodes_ = false;
}

Result<void> NavPathingDistanceResult::Add(const NavPathingDistanceNode& node) noexcept {
    return nodes_.TryPushBack(node);
}

Result<void> NavPathingDistanceResult::Finish(bool outOfNodes) noexcept {
    sorted_.Clear();
    if (auto reserved = sorted_.TryReserve(nodes_.Size()); !reserved) {
        Reset();
        return reserved;
    }

    for (usize i = 0; i < nodes_.Size(); ++i) {
        (void)sorted_.TryPushBack(static_cast<uint32>(i));
    }

    const NavPathingDistanceNode* nodes = nodes_.Data();
    algo::Sort(sorted_.View(),
               [nodes](uint32 a, uint32 b) noexcept { return nodes[a].poly < nodes[b].poly; });
    outOfNodes_ = outOfNodes;
    return Result<void>::Success();
}

} // namespace rocks
