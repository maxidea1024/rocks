#include "RigTransformWrite.h"

#include <Core/Algorithms.h>

namespace rocks::rig_nodes {

uint32 KeepLastWrites(Span<RigTransformWrite> writes) noexcept {
    algo::Sort(writes, [](const RigTransformWrite& left, const RigTransformWrite& right) noexcept {
        return left.element != right.element ? left.element < right.element
                                             : left.item < right.item;
    });
    uint32 count = 0;
    for (usize index = 0; index < writes.Size(); ++index) {
        if (index + 1 == writes.Size() || writes[index + 1].element != writes[index].element) {
            writes[count++] = writes[index];
        }
    }

    return count;
}

void SortWrites(const RigHierarchy& hierarchy, RigPoseKind pose,
                Span<RigTransformWrite> writes) noexcept {
    for (RigTransformWrite& write : writes) {
        write.rank = hierarchy.ParentRank(write.element, pose);
    }

    algo::Sort(writes, [](const RigTransformWrite& left, const RigTransformWrite& right) noexcept {
        return left.rank < right.rank;
    });
}

} // namespace rocks::rig_nodes
