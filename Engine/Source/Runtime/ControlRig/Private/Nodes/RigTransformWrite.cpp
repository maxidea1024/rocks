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

void WriteAll(const RigHierarchy& hierarchy, const RigElementWriter& writer,
              Span<RigTransformWrite> writes) noexcept {
    const Span<RigTransformWrite> kept = writes.Left(KeepLastWrites(writes));
    for (const RigPoseKind pose : writer.Poses()) {
        SortWrites(hierarchy, pose, kept);
        for (const RigTransformWrite& write : kept) {
            writer.Write(write.element, write.target, pose);
        }
    }
}

} // namespace rocks::rig_nodes
