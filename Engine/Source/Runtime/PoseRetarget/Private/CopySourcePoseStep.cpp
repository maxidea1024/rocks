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

        const int32 parent = hierarchy.ParentIndex(made.target);
        for (usize before = bones_.Size(); index > 0 && before > first; --before) {
            if (static_cast<int32>(bones_[before - 1].target) == parent) {
                made.parent = static_cast<int32>(before - 1 - first);
                break;
            }
        }

        made.source = source.FindBone(hierarchy.BoneName(made.target));
        if (made.source >= 0) {
            copies = true;
            // 두 뼈대의 중간 본이 달라도, 대상의 부모에서 본 자리를 얻는다.
            const int32 namesake =
                parent < 0 ? -1 : source.FindBone(hierarchy.BoneName(static_cast<uint32>(parent)));
            made.sourceParent =
                namesake >= 0 ? namesake : source.ParentIndex(static_cast<uint32>(made.source));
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

            const Transform3d now = pose.Component(bone.target);
            Vec3d position = now.translation;
            Quatd rotation = now.rotation;
            const int32 parentBone = pose.Hierarchy().ParentIndex(bone.target);
            const Transform3d parent = parentBone < 0
                                           ? Transform3d::Identity()
                                           : pose.Component(static_cast<uint32>(parentBone));
            Vec3d parentPosition = parent.translation;
            Quatd parentRotation = parent.rotation;
            if (bone.parent >= 0) {
                const usize place = own.places[static_cast<usize>(bone.parent)];
                parentPosition = own.positions[place];
                parentRotation = own.rotations[place];
            }

            if (bone.source >= 0) {
                const Transform3d& from = frame.source[static_cast<usize>(bone.source)];
                const Transform3d fromParent =
                    bone.sourceParent < 0 ? Transform3d::Identity()
                                          : frame.source[static_cast<usize>(bone.sourceParent)];
                position =
                    parentPosition + parentRotation.RotateVector(fromParent.rotation.UnrotateVector(
                                         from.translation - fromParent.translation));
                rotation = parentRotation * (fromParent.rotation.Conjugate() * from.rotation);
            } else {
                // 원본에 없는 본은 지금 모양으로 부모를 따라간다.
                position =
                    parentPosition + parentRotation.RotateVector(parent.rotation.UnrotateVector(
                                         now.translation - parent.translation));
                rotation = parentRotation * (parent.rotation.Conjugate() * now.rotation);
            }

            own.bones[count] = bone.target;
            own.places[index] = count;
            own.positions[count] = position;
            own.rotations[count] = ik_math::Renormalize(rotation);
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
