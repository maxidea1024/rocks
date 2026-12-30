#include "RigBoneTree.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>

namespace rocks::rig_nodes {

void RigBoneTree::Begin(uint32 root) noexcept {
    for (uint32& node : nodeOf) {
        node = NoNode;
    }

    found[0] = root;
    nodeOf[root] = root;
    count = 1;
}

void RigBoneTree::AddPath(const RigHierarchy& hierarchy, uint32 element) noexcept {
    // Order 전의 nodeOf에는 부모인 요소를 적어 둔다.
    while (nodeOf[element] == NoNode) {
        uint32 parent = hierarchy.FirstParent(element);
        while (parent != found[0] && isSkipped[parent]) {
            parent = hierarchy.FirstParent(parent);
        }

        found[count++] = element;
        nodeOf[element] = parent;
        element = parent;
    }
}

void RigBoneTree::Order() noexcept {
    const Span<uint32> added = found.Slice(0, count);
    const uint32 root = added[0];
    algo::Sort(added.Slice(1, count - 1));
    // 요소의 부모를 옮겨 적고 나면 nodeOf에 found의 번호를 적을 수 있다.
    for (uint32 index = 0; index < count; ++index) {
        foundParents[index] = nodeOf[added[index]];
        firstChildren[index] = NoNode;
    }

    for (uint32 index = 0; index < count; ++index) {
        nodeOf[added[index]] = index;
    }

    ROCKS_ASSERT(foundParents[0] == root);
    foundParents[0] = 0;
    nextSiblings[0] = NoNode;
    // 뒤에서부터 앞에 끼우므로 번호가 작은 자식이 앞에 온다.
    for (uint32 index = count - 1; index > 0; --index) {
        const uint32 parent = nodeOf[foundParents[index]];
        foundParents[index] = parent;
        nextSiblings[index] = firstChildren[parent];
        firstChildren[parent] = index;
    }

    uint32 current = 0;
    for (uint32 node = 0; node < count; ++node) {
        elements[node] = added[current];
        // 부모는 이미 놓았으므로 nodeOf에 노드의 번호가 있다.
        parents[node] = node == 0 ? 0 : nodeOf[added[foundParents[current]]];
        nodeOf[added[current]] = node;
        if (firstChildren[current] != NoNode) {
            current = firstChildren[current];
            continue;
        }

        while (current != 0 && nextSiblings[current] == NoNode) {
            current = foundParents[current];
        }

        current = current == 0 ? 0 : nextSiblings[current];
    }
}

} // namespace rocks::rig_nodes
