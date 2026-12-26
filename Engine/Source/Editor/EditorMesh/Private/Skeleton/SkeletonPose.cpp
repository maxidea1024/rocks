#include "SkeletonPose.h"

#include <Core/Move.h>

namespace rocks::editor {

uint32 SkeletonPose::Find(const SkeletonItemRef& ref) const noexcept {
    const uint32* found = ref.IsSocket() ? nullptr : byName_.Find(ref.name);
    return found != nullptr ? *found : NoSkeletonJoint;
}

Result<void> SkeletonPose::SetJoints(const SkeletonPoseKey& key,
                                     Array<SkeletonJoint>&& joints) noexcept {
    Clear();
    for (usize joint = 0; joint < joints.Size(); ++joint) {
        if (joints[joint].parent >= static_cast<int32>(joint)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Result<void> ready = transforms_.TryResize(joints.Size());
    if (ready) {
        ready = byName_.Reserve(joints.Size());
    }

    for (uint32 joint = 0; ready && joint < joints.Size(); ++joint) {
        const Name name = joints[joint].ref.name;
        if (!name.IsNone()) {
            // 같은 이름이면 앞의 것이다.
            const auto added = byName_.FindOrAdd(name, joint);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    if (!ready) {
        Clear();
        return ready;
    }

    joints_ = Move(joints);
    key_ = key;
    return ready;
}

Result<void> SkeletonPose::SetTransforms(Span<const Transform3f> transforms) noexcept {
    if (transforms.Size() != joints_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize joint = 0; joint < transforms.Size(); ++joint) {
        transforms_[joint] = transforms[joint].ToTransform();
    }

    return Result<void>::Success();
}

void SkeletonPose::Clear() noexcept {
    key_ = {};
    joints_.Clear();
    transforms_.Clear();
    byName_.Clear();
}

} // namespace rocks::editor
