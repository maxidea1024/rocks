#include <Animation/Skeleton.h>
#include <AnimationRuntime/SkeletonBoneTable.h>

namespace rocks {

int32 SkeletonBoneTable::FindBone(Name name) const noexcept {
    for (usize index = 0; index < names_.Size(); ++index) {
        if (names_[index] == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

Result<void> BuildSkeletonBoneTable(const Skeleton& skeleton, SkeletonBoneTable& out) noexcept {
    SkeletonBoneTable built(out.names_.GetAllocator());
    const usize rawCount = skeleton.bones.bones.Size();
    const usize capacity = rawCount + skeleton.virtualBones.Size();
    if (auto reserved = built.names_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    if (auto reserved = built.parents_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    for (const BoneInfo& bone : skeleton.bones.bones) {
        (void)built.names_.TryPushBack(bone.name);
        (void)built.parents_.TryPushBack(bone.parentIndex);
    }

    built.rawBoneCount_ = static_cast<uint32>(rawCount);
    // 가상 본: 원본·대상을 지금까지의 표에서 찾아 둘 다 있을 때만 넣는다(3.3절 3, UE
    // RebuildRefSkeleton).
    for (const VirtualBone& virtualBone : skeleton.virtualBones) {
        const int32 source = built.FindBone(virtualBone.sourceBone);
        if (source < 0 || built.FindBone(virtualBone.targetBone) < 0) {
            continue;
        }

        (void)built.names_.TryPushBack(virtualBone.name);
        (void)built.parents_.TryPushBack(source);
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
