#include "ClipKeyRecorder.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <PoseRetargetTools/ClipRetarget.h>

namespace rocks::clip_retarget {

namespace {

bool IsClose(const Vec3& a, const Vec3& b, float tolerance) noexcept {
    return (a - b).GetAbs().MaxComponent() <= tolerance;
}

bool IsClose(const Quat& a, const Quat& b, float tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
           math::Abs(a.z - b.z) <= tolerance && math::Abs(a.w - b.w) <= tolerance;
}

// q와 −q는 같은 회전이다. from과 가까운 쪽을 준다.
Quat NearSide(const Quat& rotation, const Quat& from) noexcept {
    return Dot(rotation, from) < 0.0f ? Quat(-rotation.x, -rotation.y, -rotation.z, -rotation.w)
                                      : rotation;
}

bool StaysAt(const Transform3f& reference, const ClipTrack& track) noexcept {
    return track.translation.Size() == 1 && track.rotation.Size() == 1 && track.scale.Size() == 1 &&
           IsClose(track.translation[0], reference.translation, ClipRetargetTranslationTolerance) &&
           IsClose(track.rotation[0], NearSide(reference.rotation, track.rotation[0]),
                   ClipRetargetRotationTolerance) &&
           IsClose(track.scale[0], reference.scale, ClipRetargetScaleTolerance);
}

// 모든 키가 첫 키와 같으면 첫 키만 남긴다.
template <class T>
Result<void> Fold(Array<T>& keys, float tolerance) noexcept {
    for (const T& key : keys) {
        if (!IsClose(key, keys[0], tolerance)) {
            return Result<void>::Success();
        }
    }

    const T first = keys[0];
    keys.Clear();
    if (auto kept = keys.TryPushBack(first); !kept) {
        return kept;
    }

    return keys.TryShrink();
}

} // namespace

ClipKeyRecorder::ClipKeyRecorder(const PoseSkeleton& bones, Allocator& allocator) noexcept
    : bones_(&bones), boneOf_(allocator), tracks_(allocator) {
}

Result<void> ClipKeyRecorder::Begin(uint32 keys) noexcept {
    for (uint32 bone = 0; bone < bones_->RawBoneCount(); ++bone) {
        // 틀 때는 뼈대의 본으로만 찾는다.
        if (bones_->MeshToSkeleton(bone) < 0) {
            continue;
        }

        ClipTrack track(tracks_.GetAllocator());
        track.bone = bones_->BoneName(bone);
        auto step = track.translation.TryReserve(keys);
        if (step) {
            step = track.rotation.TryReserve(keys);
        }

        if (step) {
            step = track.scale.TryReserve(keys);
        }

        if (step) {
            step = boneOf_.TryPushBack(static_cast<uint16>(bone));
        }

        if (step) {
            step = tracks_.TryPushBack(Move(track));
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

void ClipKeyRecorder::Record(Span<const Transform3f> local) noexcept {
    ROCKS_ASSERT(local.Size() == bones_->BoneCount());
    for (usize index = 0; index < tracks_.Size(); ++index) {
        const Transform3f& value = local[boneOf_[index]];
        ClipTrack& track = tracks_[index];
        const bool isFirst = track.rotation.IsEmpty();
        const Quat before = isFirst ? bones_->ReferenceLocal()[boneOf_[index]].rotation
                                    : track.rotation[track.rotation.Size() - 1];
        ROCKS_ASSERT(track.rotation.Size() < track.rotation.Capacity());
        // Begin이 자리를 잡아 두어 실패하지 않는다.
        (void)track.translation.TryPushBack(value.translation);
        (void)track.rotation.TryPushBack(NearSide(value.rotation, before));
        (void)track.scale.TryPushBack(value.scale);
    }
}

bool ClipKeyRecorder::CanLeaveOut(uint32 bone, bool isAdditive,
                                  const ClipTrack& track) const noexcept {
    return StaysAt(bones_->SkeletonReferenceLocal()[bone], track) &&
           (isAdditive || StaysAt(bones_->ReferenceLocal()[bone], track));
}

Name ClipKeyRecorder::FindLostTranslation(bool isAdditive) const noexcept {
    const Span<const Transform3f> reference =
        isAdditive ? bones_->SkeletonReferenceLocal() : bones_->ReferenceLocal();
    for (usize index = 0; index < tracks_.Size(); ++index) {
        const uint32 bone = boneOf_[index];
        if (bones_->RetargetMode(bone) != BoneTranslationRetarget::Skeleton) {
            continue;
        }

        for (const Vec3& key : tracks_[index].translation) {
            if (!IsClose(key, reference[bone].translation, ClipRetargetLostTranslation)) {
                return tracks_[index].bone;
            }
        }
    }

    return Name{};
}

Result<void> ClipKeyRecorder::TakeTracks(bool keepsOnlyMoved, bool isAdditive,
                                         Array<ClipTrack>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < tracks_.Size(); ++index) {
        ClipTrack& track = tracks_[index];
        auto step = Fold(track.translation, ClipRetargetTranslationTolerance);
        if (step) {
            step = Fold(track.rotation, ClipRetargetRotationTolerance);
        }

        if (step) {
            step = Fold(track.scale, ClipRetargetScaleTolerance);
        }

        if (step && !(keepsOnlyMoved && CanLeaveOut(boneOf_[index], isAdditive, track))) {
            step = out.TryPushBack(Move(track));
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::clip_retarget
