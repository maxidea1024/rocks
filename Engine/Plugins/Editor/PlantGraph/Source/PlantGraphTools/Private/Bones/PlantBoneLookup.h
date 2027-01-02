#pragma once

#include <PlantGraphTools/Bones/PlantBones.h>

namespace rocks::plant {

// 가지의 pointInBranch번째 점이나 그 앞에 놓인 마지막 본이다(Docs/Design/Foliage 18.3절).
inline uint32 LastBoneAt(const PlantBones& bones, uint32 branch, uint32 pointInBranch) noexcept {
    const PlantBoneChain& chain = bones.chains[branch];
    // 첫 본은 첫 점에 있다.
    uint32 low = chain.firstBone;
    uint32 high = chain.firstBone + chain.boneCount;
    while (low + 1 < high) {
        const uint32 middle = low + (high - low) / 2;
        if (bones.bones[middle].pointInBranch <= pointInBranch) {
            low = middle;
        } else {
            high = middle;
        }
    }

    return low;
}

} // namespace rocks::plant
