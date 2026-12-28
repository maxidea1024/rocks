#include "RetargetTestSkeleton.h"

namespace rocks::retarget_test {

TestSkeleton::TestSkeleton(NamePool& namePool, Allocator& arrayAllocator) noexcept
    : names(namePool), allocator(arrayAllocator), boneNames(arrayAllocator),
      parents(arrayAllocator), reference(arrayAllocator), pose(arrayAllocator) {
}

uint32 TestSkeleton::Add(StringView name, int32 parent, const Vec3& translation,
                         const Quat& rotation, const Vec3& scale) noexcept {
    const uint32 bone = AddVirtual(name, parent);
    reference[bone] = Transform3f(rotation, translation, scale);
    pose[bone] = reference[bone];
    rawBoneCount = Count();
    return bone;
}

uint32 TestSkeleton::AddVirtual(StringView name, int32 parent) noexcept {
    auto interned = names.TryIntern(name);
    ready = ready && interned.IsOk() &&
            boneNames.TryPushBack(interned ? interned.Value() : Name{}).IsOk() &&
            parents.TryPushBack(parent).IsOk() &&
            reference.TryPushBack(Transform3f::Identity()).IsOk() &&
            pose.TryPushBack(Transform3f::Identity()).IsOk();
    return Count() - 1;
}

uint32 TestSkeleton::Find(StringView name) noexcept {
    auto interned = names.TryIntern(name);
    for (uint32 bone = 0; interned && bone < Count(); ++bone) {
        if (boneNames[bone] == interned.Value()) {
            return bone;
        }
    }

    ready = false;
    return 0;
}

void TestSkeleton::ResetPose() noexcept {
    for (usize bone = 0; bone < pose.Size(); ++bone) {
        pose[bone] = reference[bone];
    }
}

void TestSkeleton::Turn(uint32 bone, const Quatd& rotation) noexcept {
    auto turned = (Quatd(pose[bone].rotation) * rotation).TryNormalize();
    ready = ready && turned.IsOk();
    if (turned) {
        pose[bone].rotation = Quat(turned.Value());
    }
}

IkHierarchyInput TestSkeleton::Input() const noexcept {
    IkHierarchyInput input;
    input.names = boneNames.View();
    input.parents = parents.View();
    input.referenceLocal = reference.View();
    input.rawBoneCount = rawBoneCount;
    return input;
}

Array<Transform3d> TestSkeleton::ComponentOf(Span<const Transform3f> local) noexcept {
    Array<Transform3d> component(allocator);
    ready = ready && component.TryResize(local.Size()).IsOk();
    for (usize bone = 0; ready && bone < local.Size(); ++bone) {
        const Transform3d own = local[bone].ToTransform3d();
        component[bone] = parents[bone] < 0
                              ? own
                              : Transform3d::MultiplyDiscardShear(
                                    own, component[static_cast<usize>(parents[bone])]);
    }

    return component;
}

Array<Transform3f> TestSkeleton::PoseComponent() noexcept {
    const Array<Transform3d> component = ComponentOf(pose.View());
    Array<Transform3f> rounded(allocator);
    for (const Transform3d& bone : component) {
        ready = ready && rounded.TryPushBack(bone.RoundToTransform3f()).IsOk();
    }

    return rounded;
}

} // namespace rocks::retarget_test
