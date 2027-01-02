#include "PosedSkeleton.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetSkeleton.h>

namespace rocks::retarget_edit_detail {

namespace {

constexpr double LeastTurnAngle = 0.05 * math::Pi<double> / 180.0;

} // namespace

bool IsLeastTurn(const Quatd& rotation) noexcept {
    return AngularDistance(rotation, Quatd::Identity()) < LeastTurnAngle;
}

PosedSkeleton::PosedSkeleton(Allocator& allocator) noexcept
    : local_(allocator), referenceComponent_(allocator), component_(allocator),
      referenceRotation_(allocator), turn_(allocator), isChanged_(allocator), rowBones_(allocator) {
}

Result<void> PosedSkeleton::Build(const RetargetAlignSide& side,
                                  const RetargetPose* pose) noexcept {
    if (side.skeleton == nullptr ||
        side.skeleton->Hierarchy().BoneCount() != side.referenceLocal.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bones_ = &side.skeleton->Hierarchy();
    pose_ = pose;
    pelvis_ = bones_->FindBone(side.skeleton->PelvisBone());
    const usize count = side.referenceLocal.Size();
    auto done = local_.TryResize(count);
    done = done ? referenceComponent_.TryResize(count) : Move(done);
    done = done ? component_.TryResize(count) : Move(done);
    done = done ? referenceRotation_.TryResize(count) : Move(done);
    done = done ? turn_.TryResize(count) : Move(done);
    done = done ? isChanged_.TryResize(count) : Move(done);
    if (!done) {
        return done;
    }

    // 부모가 늘 자식보다 앞이다.
    for (uint32 bone = 0; bone < count; ++bone) {
        local_[bone] = side.referenceLocal[bone].ToTransform3d();
        auto unit = local_[bone].rotation.TryNormalize();
        referenceRotation_[bone] = unit ? unit.Value() : Quatd::Identity();
        UpdateComponent(bone);
        referenceComponent_[bone] = component_[bone];
    }

    return pose != nullptr ? ReadPose(*pose) : Result<void>::Success();
}

Result<void> PosedSkeleton::ReadPose(const RetargetPose& pose) noexcept {
    if (auto sized = rowBones_.TryReserve(pose.rotations.Size()); !sized) {
        return sized;
    }

    for (const RetargetBoneRotation& row : pose.rotations) {
        const int32 bone = bones_->FindBone(row.bone);
        if (auto added = rowBones_.TryPushBack(bone); !added) {
            return added;
        }

        // 같은 본의 줄이 둘이면 뒤의 것이 이긴다. 연결할 때와 같다.
        if (auto unit = row.rotation.TryNormalize(); unit && bone >= 0) {
            turn_[static_cast<usize>(bone)] = unit.Value();
        }
    }

    PlacePelvis(pose.pelvisOffset);
    for (uint32 bone = 0; bone < local_.Size(); ++bone) {
        local_[bone].rotation = LocalRotation(bone);
        UpdateComponent(bone);
    }

    return Result<void>::Success();
}

void PosedSkeleton::PlacePelvis(const Vec3& offset) noexcept {
    if (pelvis_ < 0 || !offset.IsFinite()) {
        return;
    }

    const uint32 bone = static_cast<uint32>(pelvis_);
    const int32 parent = bones_->ParentIndex(bone);
    const Vec3d position = referenceComponent_[bone].translation + Vec3d(offset);
    if (parent < 0) {
        local_[bone].translation = position;
        return;
    }

    // 부모의 크기에 0이 있으면 옮길 수 없어 그대로 둔다.
    if (auto local =
            referenceComponent_[static_cast<usize>(parent)].TryInverseTransformPoint(position)) {
        local_[bone].translation = local.Value();
    }
}

void PosedSkeleton::UpdateComponent(uint32 bone) noexcept {
    const int32 parent = bones_->ParentIndex(bone);
    component_[bone] = parent < 0 ? local_[bone]
                                  : Transform3d::MultiplyDiscardShear(
                                        local_[bone], component_[static_cast<usize>(parent)]);
}

Quatd PosedSkeleton::ParentRotation(uint32 bone) const noexcept {
    const int32 parent = bones_->ParentIndex(bone);
    if (parent < 0) {
        return Quatd::Identity();
    }

    auto unit = component_[static_cast<usize>(parent)].rotation.TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

void PosedSkeleton::SetLocalRotation(uint32 bone, const Quatd& rotation) noexcept {
    turn_[bone] = referenceRotation_[bone].Conjugate() * rotation;
    isChanged_[bone] = 1;
    local_[bone].rotation = rotation;
    UpdateComponent(bone);
    for (const uint32 below : bones_->Descendants(bone)) {
        UpdateComponent(below);
    }
}

Result<void> PosedSkeleton::Write(RetargetPose& out) const noexcept {
    out.rotations.Clear();
    out.pelvisOffset = pose_ != nullptr ? pose_->pelvisOffset : Vec3::Zero();
    auto done = Result<void>::Success();
    for (uint32 bone = 0; done && bone < local_.Size(); ++bone) {
        if (isChanged_[bone] != 0) {
            auto unit = turn_[bone].TryNormalize();
            if (unit && !IsLeastTurn(unit.Value())) {
                done = out.rotations.TryPushBack(
                    RetargetBoneRotation{bones_->BoneName(bone), unit.Value()});
            }

            continue;
        }

        for (usize row = 0; done && row < rowBones_.Size(); ++row) {
            if (rowBones_[row] == static_cast<int32>(bone)) {
                done = out.rotations.TryPushBack(pose_->rotations[row]);
            }
        }
    }

    for (usize row = 0; done && row < rowBones_.Size(); ++row) {
        if (rowBones_[row] < 0) {
            done = out.rotations.TryPushBack(pose_->rotations[row]);
        }
    }

    return done;
}

} // namespace rocks::retarget_edit_detail
