#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor::detail {

// 어느 루트에도 들지 않음이다(RootOf).
inline constexpr uint32 OutsideRoots = NumericLimits<uint32>::Max();

// 함께 지우거나 만드는 루트들의 노드 하나와 그 루트 번호다. 목록은 handle 순(ObjectHandleLess)으로
// 정렬해 쓴다.
struct RootNode {
    ObjectHandle handle{};
    uint32 root = 0;
};

// handle의 루트 번호다(없으면 OutsideRoots).
inline uint32 RootOf(Span<const RootNode> nodes, ObjectHandle handle) noexcept {
    usize low = 0;
    usize high = nodes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(nodes[middle].handle, handle)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < nodes.Size() && nodes[low].handle == handle ? nodes[low].root : OutsideRoots;
}

} // namespace rocks::editor::detail
