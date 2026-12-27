#include "PoseMath.h"
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

Quat ScaledRotation(const Quat& value, float weight) noexcept {
    return Quat(value.x * weight, value.y * weight, value.z * weight, value.w * weight);
}

// value에 delta를 weight만큼 더한다. isFull이면 회전을 항등에서 섞지 않고 delta를 그대로 곱한다.
void AddWeighted(Transform3f& value, const Transform3f& delta, float weight, bool isFull) noexcept {
    Quat rotation = ScaledRotation(delta.rotation, weight);
    if (!isFull) {
        // UE BlendFromIdentityAndAccumulate: 항등(부호는 delta.w 쪽)에서 delta로 w만큼.
        const float identityW = (delta.rotation.w >= 0.0f ? 1.0f : -1.0f) * (1.0f - weight);
        rotation = animation_runtime_detail::NormalizeOrIdentity(
            Quat(rotation.x, rotation.y, rotation.z, rotation.w + identityW));
    }

    value.rotation = rotation * value.rotation;
    value.translation = value.translation + delta.translation * weight;
    value.scale = value.scale * (Vec3::One() + delta.scale * weight);
}

// UE AccumulateLocalSpaceAdditivePoseInternal(weight는 의미 있음).
void AccumulateLocalAdditive(Span<Transform3f> base, Span<const Transform3f> additive, float weight,
                             Span<const uint16> bones) noexcept {
    const bool isFull = animation_runtime_detail::IsFullWeight(weight);
    for (const uint16 bone : bones) {
        AddWeighted(base[bone], additive[bone], weight, isFull);
    }
}

void NormalizeRotations(Span<Transform3f> pose, Span<const uint16> bones) noexcept {
    for (const uint16 bone : bones) {
        pose[bone].rotation = animation_runtime_detail::NormalizeOrIdentity(pose[bone].rotation);
    }
}

} // namespace

void ResetToAdditiveIdentity(Span<const uint16> bones, Span<Transform3f> local) noexcept {
    for (const uint16 bone : bones) {
        local[bone] = Transform3f(Quat::Identity(), Vec3::Zero(), Vec3::Zero());
    }
}

void ConvertToAdditive(Span<Transform3f> target, Span<const Transform3f> base,
                       Span<const uint16> bones) noexcept {
    ROCKS_ASSERT(target.Size() == base.Size());
    for (const uint16 bone : bones) {
        Transform3f& value = target[bone];
        const Transform3f& reference = base[bone];
        value.rotation = animation_runtime_detail::NormalizeOrIdentity(
            value.rotation * reference.rotation.Conjugate());
        value.translation = value.translation - reference.translation;
        value.scale = Vec3(
            value.scale.x * animation_runtime_detail::SafeScaleReciprocal(reference.scale.x) - 1.0f,
            value.scale.y * animation_runtime_detail::SafeScaleReciprocal(reference.scale.y) - 1.0f,
            value.scale.z * animation_runtime_detail::SafeScaleReciprocal(reference.scale.z) -
                1.0f);
    }
}

void ConvertToMeshRotation(const PoseSkeleton& skeleton, Span<Transform3f> local,
                           Span<const uint16> bones) noexcept {
    ROCKS_ASSERT(local.Size() == skeleton.BoneCount());
    for (const uint16 bone : bones) {
        const int32 parent = skeleton.ParentIndex(bone);
        if (parent >= 0) {
            local[bone].rotation = local[parent].rotation * local[bone].rotation;
        }
    }
}

void ConvertMeshRotationToLocal(const PoseSkeleton& skeleton, Span<Transform3f> pose,
                                Span<const uint16> bones) noexcept {
    ROCKS_ASSERT(pose.Size() == skeleton.BoneCount());
    for (usize index = bones.Size(); index > 0; --index) {
        const uint16 bone = bones[index - 1];
        const int32 parent = skeleton.ParentIndex(bone);
        if (parent >= 0) {
            pose[bone].rotation = pose[parent].rotation.Conjugate() * pose[bone].rotation;
        }
    }
}

void AccumulateAdditive(const PoseSkeleton& skeleton, Span<Transform3f> base,
                        Span<const Transform3f> additive, float weight, AdditiveType type,
                        Span<const uint16> bones) noexcept {
    ROCKS_ASSERT(type != AdditiveType::None);
    ROCKS_ASSERT(base.Size() == skeleton.BoneCount() && additive.Size() == base.Size());
    if (animation_runtime_detail::IsRelevantWeight(weight)) {
        if (type == AdditiveType::MeshSpaceRotation) {
            ConvertToMeshRotation(skeleton, base, bones);
            AccumulateLocalAdditive(base, additive, weight, bones);
            ConvertMeshRotationToLocal(skeleton, base, bones);
        } else {
            AccumulateLocalAdditive(base, additive, weight, bones);
        }
    }

    NormalizeRotations(base, bones);
}

void AccumulateAdditiveByBone(const PoseSkeleton& skeleton, Span<Transform3f> base,
                              Span<const Transform3f> additive, Span<const float> weights,
                              AdditiveType type, Span<const uint16> bones) noexcept {
    ROCKS_ASSERT(type != AdditiveType::None);
    ROCKS_ASSERT(base.Size() == skeleton.BoneCount() && additive.Size() == base.Size());
    ROCKS_ASSERT(weights.Size() == base.Size());
    const bool isMeshSpace = type == AdditiveType::MeshSpaceRotation;
    if (isMeshSpace) {
        ConvertToMeshRotation(skeleton, base, bones);
    }

    for (const uint16 bone : bones) {
        AddWeighted(base[bone], additive[bone], weights[bone], false);
    }

    if (isMeshSpace) {
        ConvertMeshRotationToLocal(skeleton, base, bones);
    }

    NormalizeRotations(base, bones);
}

} // namespace rocks
