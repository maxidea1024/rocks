#include "CopySourcePoseStep.h"
#include "CopySourcePoseWork.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>

namespace rocks {

Result<UniquePtr<RetargetStep>> CopySourcePoseStep::Make(const CopySourcePoseSettings& settings,
                                                         Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<CopySourcePoseStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    CopySourcePoseSettings& copy = made.Value()->settings_;
    copy.startBone = settings.startBone;
    if (auto copied = copy.excludedBones.TryAppend(settings.excludedBones.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>>
CopySourcePoseStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> CopySourcePoseStep::Bind(RetargetBindContext& context) noexcept {
    const IkHierarchy& hierarchy = context.Target().Hierarchy();
    Array<uint32> excluded(bones_.GetAllocator());
    for (const Name name : settings_.excludedBones) {
        const int32 bone = context.FindBone(name, RetargetSide::Target);
        if (bone < 0) {
            continue;
        }

        if (auto added = excluded.TryPushBack(static_cast<uint32>(bone)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (settings_.startBone != Name{}) {
        const int32 start = context.FindBone(settings_.startBone, RetargetSide::Target);
        if (start < 0) {
            return Result<bool>::Success(false);
        }

        if (auto added = AddBranch(context, static_cast<uint32>(start), excluded); !added) {
            return Result<bool>::Failure(added.Error());
        }
    } else {
        for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
            if (hierarchy.ParentIndex(bone) >= 0 || hierarchy.IsVirtual(bone)) {
                continue;
            }

            if (auto added = AddBranch(context, bone, excluded); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    if (branches_.IsEmpty()) {
        context.Report(RetargetBindIssue::Kind::NoSharedBones, settings_.startBone);
    }

    return Result<bool>::Success(!branches_.IsEmpty());
}

int32 CopySourcePoseStep::FindInBranch(usize first, int32 target) const noexcept {
    for (usize index = bones_.Size(); index > first; --index) {
        if (static_cast<int32>(bones_[index - 1].target) == target) {
            return static_cast<int32>(index - 1 - first);
        }
    }

    return -1;
}

Result<void> CopySourcePoseStep::AddBranch(const RetargetBindContext& context, uint32 start,
                                           const Array<uint32>& excluded) noexcept {
    const IkHierarchy& hierarchy = context.Target().Hierarchy();
    const IkHierarchy& source = context.Source().Hierarchy();
    const usize first = bones_.Size();
    bool copies = false;
    const Span<const uint32> below = hierarchy.Descendants(start);
    for (usize index = 0; index <= below.Size(); ++index) {
        Bone made;
        made.target = index == 0 ? start : below[index - 1];
        bool isLeftOut = hierarchy.IsVirtual(made.target);
        for (const uint32 bone : excluded) {
            isLeftOut = isLeftOut || hierarchy.IsAncestorOrSelf(bone, made.target);
        }

        if (isLeftOut) {
            continue;
        }

        made.parent = FindInBranch(first, hierarchy.ParentIndex(made.target));
        made.source = source.FindBone(hierarchy.BoneName(made.target));
        if (made.source >= 0) {
            copies = true;
            // 두 뼈대의 중간 본이 달라도 어긋나지 않게, 둘 다 가진 조상에서 잰다.
            made.anchor = hierarchy.ParentIndex(made.target);
            while (made.anchor >= 0) {
                const uint32 above = static_cast<uint32>(made.anchor);
                made.sourceAnchor = source.FindBone(hierarchy.BoneName(above));
                if (made.sourceAnchor >= 0) {
                    break;
                }

                made.anchor = hierarchy.ParentIndex(above);
            }

            made.anchorInBranch = FindInBranch(first, made.anchor);
        }

        if (auto added = bones_.TryPushBack(made); !added) {
            return added;
        }
    }

    if (!copies) {
        return bones_.TryResize(first);
    }

    return branches_.TryPushBack({first, bones_.Size() - first});
}

Result<UniquePtr<RetargetStepWork>>
CopySourcePoseStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<CopySourcePoseWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    usize count = 0;
    for (const Branch& branch : branches_) {
        count = math::Max(count, branch.count);
    }

    CopySourcePoseWork& work = *made.Value();
    if (auto sized = work.bones.TryResize(count); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = work.places.TryResize(count); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = work.positions.TryResize(count); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = work.rotations.TryResize(count); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

bool CopySourcePoseStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    CopySourcePoseWork& own = static_cast<CopySourcePoseWork&>(work);
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (const Branch& branch : branches_) {
        const Span<const Bone> bones = bones_.View().Slice(branch.first, branch.count);
        usize count = 0;
        for (usize index = 0; index < bones.Size(); ++index) {
            const Bone& bone = bones[index];
            if (!pose.IsEvaluated(bone.target)) {
                continue;
            }

            // 원본에 없는 본은 지금 모양으로 부모를 따라간다.
            const int32 base =
                bone.source >= 0 ? bone.anchor : pose.Hierarchy().ParentIndex(bone.target);
            const int32 baseInBranch = bone.source >= 0 ? bone.anchorInBranch : bone.parent;
            const Transform3d baseNow =
                base < 0 ? Transform3d::Identity() : pose.Component(static_cast<uint32>(base));
            Vec3d basePosition = baseNow.translation;
            Quatd baseRotation = baseNow.rotation;
            if (baseInBranch >= 0) {
                const usize place = own.places[static_cast<usize>(baseInBranch)];
                basePosition = own.positions[place];
                baseRotation = own.rotations[place];
            }

            Transform3d from = baseNow;
            Transform3d to = pose.Component(bone.target);
            if (bone.source >= 0) {
                from = bone.sourceAnchor < 0 ? Transform3d::Identity()
                                             : frame.source[static_cast<usize>(bone.sourceAnchor)];
                to = frame.source[static_cast<usize>(bone.source)];
            }

            const Quatd turn = baseRotation * from.rotation.Conjugate();
            own.bones[count] = bone.target;
            own.places[index] = count;
            own.positions[count] =
                basePosition + turn.RotateVector(to.translation - from.translation);
            own.rotations[count] = ik_math::Renormalize(turn * to.rotation);
            ++count;
        }

        if (count > 0) {
            isMoved = pose.MoveBones(own.bones.View().Left(count), own.positions.View().Left(count),
                                     own.rotations.View().Left(count)) &&
                      isMoved;
        }
    }

    return isMoved;
}

} // namespace rocks
