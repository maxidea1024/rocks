#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Assert.h>

namespace rocks {

Result<void> Pose::Reset(const PoseSkeleton& skeleton) noexcept {
    const Span<const Transform3f> reference = skeleton.ReferenceLocal();
    if (auto resized = local_.TryResize(reference.Size()); !resized) {
        return resized;
    }

    for (usize bone = 0; bone < reference.Size(); ++bone) {
        local_[bone] = reference[bone];
    }

    return Result<void>::Success();
}

void ResetToReferencePose(const PoseSkeleton& skeleton, Span<const uint16> bones,
                          Span<Transform3f> local) noexcept {
    const Span<const Transform3f> reference = skeleton.ReferenceLocal();
    ROCKS_ASSERT(local.Size() == reference.Size());
    for (const uint16 bone : bones) {
        local[bone] = reference[bone];
    }
}

void FillComponentSpace(const PoseSkeleton& skeleton, Span<const Transform3f> local,
                        Span<const uint16> bones, Span<Transform3f> component) noexcept {
    ROCKS_ASSERT(local.Size() == skeleton.BoneCount());
    ROCKS_ASSERT(component.Size() == skeleton.BoneCount());
    for (const uint16 bone : bones) {
        const int32 parent = skeleton.ParentIndex(bone);
        component[bone] = parent < 0
                              ? local[bone]
                              : Transform3f::MultiplyDiscardShear(local[bone], component[parent]);
    }
}

} // namespace rocks
