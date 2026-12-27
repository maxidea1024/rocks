#include <AnimationRuntime/Blend/AnimationBlendBoneEntries.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Move.h>

namespace rocks {

Result<void> BuildAnimationBlendBoneEntries(const PoseSkeleton& bones,
                                            Span<const AnimationBlendBoneSpeed> speeds,
                                            Array<int32>& out) noexcept {
    Array<int32> entries(out.GetAllocator());
    if (auto sized = entries.TryResize(bones.BoneCount()); !sized) {
        return sized;
    }

    for (int32& entry : entries) {
        entry = NoAnimationBlendBoneEntry;
    }

    for (usize at = 0; at < speeds.Size(); ++at) {
        const int32 bone = bones.FindBone(speeds[at].bone);
        if (bone >= 0) {
            entries[static_cast<usize>(bone)] = static_cast<int32>(at);
        }
    }

    // 부모 번호가 늘 자식보다 작으므로 한 번에 자손까지 내려간다.
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        const int32 parent = bones.ParentIndex(bone);
        if (entries[bone] == NoAnimationBlendBoneEntry && parent >= 0) {
            entries[bone] = entries[static_cast<usize>(parent)];
        }
    }

    out = Move(entries);
    return Result<void>::Success();
}

} // namespace rocks
