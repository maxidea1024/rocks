#include "PerBoneBlendScratchAccess.h"
#include "PoseMath.h"
#include <AnimationRuntime/PoseBlendPerBone.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Assert.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// 회전을 섞는 공간이다(UE BlendPosesPerBoneFilter 분기 순서 — root 공간이 mesh 공간보다 먼저).
enum class PerBoneRotationSpace : uint8 {
    Local,
    Mesh,
    Root
};

// UE FQuat::FastLerp·VectorLerpQuat: b · t + a · (내적 ≥ 0 ? 1 : −1) · (1 − t)(정규화하지 않는다).
Quat PerBoneFastLerp(const Quat& a, const Quat& b, float t) noexcept {
    const float bias = Dot(a, b) >= 0.0f ? 1.0f : -1.0f;
    const float scaleA = bias * (1.0f - t);
    return Quat(b.x * t + a.x * scaleA, b.y * t + a.y * scaleA, b.z * t + a.z * scaleA,
                b.w * t + a.w * scaleA);
}

// UE FTransform::BlendWith의 부분 가중 갈래(이동·scale lerp, 회전 정규화 FastLerp).
Transform3f PerBoneBlendWith(const Transform3f& base, const Transform3f& target,
                             float weight) noexcept {
    Transform3f blended;
    blended.translation = Lerp(base.translation, target.translation, weight);
    blended.scale = Lerp(base.scale, target.scale, weight);
    blended.rotation = animation_runtime_detail::NormalizeOrIdentity(
        PerBoneFastLerp(base.rotation, target.rotation, weight));
    return blended;
}

Vec3 PerBoneSafeScaleReciprocal(const Vec3& scale) noexcept {
    return Vec3(animation_runtime_detail::SafeScaleReciprocal(scale.x),
                animation_runtime_detail::SafeScaleReciprocal(scale.y),
                animation_runtime_detail::SafeScaleReciprocal(scale.z));
}

Result<void> ResizePerBoneBuffers(Array<Quat>& first, Array<Quat>& second, Array<Quat>& third,
                                  usize count) noexcept {
    if (auto resized = first.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = second.TryResize(count); !resized) {
        return resized;
    }

    return third.TryResize(count);
}

Result<void> ResizePerBoneBuffers(Array<Vec3>& first, Array<Vec3>& second, Array<Vec3>& third,
                                  usize count) noexcept {
    if (auto resized = first.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = second.TryResize(count); !resized) {
        return resized;
    }

    return third.TryResize(count);
}

} // namespace

Result<void> BlendPosesPerBoneFilter(const PoseSkeleton& skeleton, Span<const Transform3f> base,
                                     Span<const Span<const Transform3f>> blendPoses,
                                     Span<const BoneMaskWeight> weights, PerBoneBlendFlags flags,
                                     Span<const uint16> bones, Span<Transform3f> out,
                                     Span<float> maxPoseWeights,
                                     PerBoneBlendScratch& scratch) noexcept {
    using animation_runtime_detail::IsFullWeight;
    using animation_runtime_detail::IsRelevantWeight;
    using animation_runtime_detail::PerBoneBlendScratchAccess;
    const usize boneCount = skeleton.BoneCount();
    ROCKS_ASSERT(base.Size() == boneCount && out.Size() == boneCount);
    ROCKS_ASSERT(weights.Size() == boneCount);
    ROCKS_ASSERT(out.Data() != base.Data());
    if (blendPoses.Size() == 0) {
        for (const uint16 bone : bones) {
            out[bone] = base[bone];
        }

        return Result<void>::Success();
    }

    ROCKS_ASSERT(maxPoseWeights.Size() == blendPoses.Size());
    for (const Span<const Transform3f>& pose : blendPoses) {
        ROCKS_ASSERT(pose.Size() == boneCount && pose.Data() != out.Data());
        (void)pose;
    }

    PerBoneRotationSpace rotationSpace = PerBoneRotationSpace::Local;
    if (HasPerBoneBlendFlag(flags, PerBoneBlendFlags::RootSpaceRotation)) {
        rotationSpace = PerBoneRotationSpace::Root;
    } else if (HasPerBoneBlendFlag(flags, PerBoneBlendFlags::MeshSpaceRotation)) {
        rotationSpace = PerBoneRotationSpace::Mesh;
    }

    const bool meshScale = HasPerBoneBlendFlag(flags, PerBoneBlendFlags::MeshSpaceScale);
    const bool spaceRotation = rotationSpace != PerBoneRotationSpace::Local;
    Array<Quat>& sourceRotations = PerBoneBlendScratchAccess::SourceRotations(scratch);
    Array<Quat>& targetRotations = PerBoneBlendScratchAccess::TargetRotations(scratch);
    Array<Quat>& blendRotations = PerBoneBlendScratchAccess::BlendRotations(scratch);
    Array<Vec3>& sourceScales = PerBoneBlendScratchAccess::SourceScales(scratch);
    Array<Vec3>& targetScales = PerBoneBlendScratchAccess::TargetScales(scratch);
    Array<Vec3>& blendScales = PerBoneBlendScratchAccess::BlendScales(scratch);
    if (spaceRotation) {
        if (auto resized =
                ResizePerBoneBuffers(sourceRotations, targetRotations, blendRotations, boneCount);
            !resized) {
            return resized;
        }
    }

    if (meshScale) {
        if (auto resized = ResizePerBoneBuffers(sourceScales, targetScales, blendScales, boneCount);
            !resized) {
            return resized;
        }
    }

    for (float& weight : maxPoseWeights) {
        weight = 0.0f;
    }

    for (const uint16 bone : bones) {
        const int32 poseIndex = weights[bone].sourceIndex;
        ROCKS_ASSERT(poseIndex >= 0 && static_cast<usize>(poseIndex) < blendPoses.Size());
        const Transform3f& baseAtom = base[bone];
        const Transform3f& targetAtom = blendPoses[static_cast<usize>(poseIndex)][bone];
        const int32 parent = skeleton.ParentIndex(bone);
        if (spaceRotation) {
            if (parent >= 0) {
                sourceRotations[bone] = sourceRotations[parent] * baseAtom.rotation;
                targetRotations[bone] = targetRotations[parent] * targetAtom.rotation;
            } else if (rotationSpace == PerBoneRotationSpace::Root) {
                // 루트 회전은 빼고 본다(UE: root 공간 회전).
                sourceRotations[bone] = Quat::Identity();
                targetRotations[bone] = Quat::Identity();
            } else {
                sourceRotations[bone] = baseAtom.rotation;
                targetRotations[bone] = targetAtom.rotation;
            }
        }

        if (meshScale) {
            const Vec3 parentSource = parent >= 0 ? sourceScales[parent] : Vec3::One();
            const Vec3 parentTarget = parent >= 0 ? targetScales[parent] : Vec3::One();
            sourceScales[bone] = parentSource * baseAtom.scale;
            targetScales[bone] = parentTarget * targetAtom.scale;
        }

        const float weight = math::Clamp(weights[bone].weight, 0.0f, 1.0f);
        float& maxWeight = maxPoseWeights[static_cast<usize>(poseIndex)];
        maxWeight = math::Max(maxWeight, weight);
        Transform3f blendAtom;
        if (!IsRelevantWeight(weight)) {
            blendAtom = baseAtom;
            if (spaceRotation) {
                blendRotations[bone] = sourceRotations[bone];
            }

            if (meshScale) {
                blendScales[bone] = sourceScales[bone];
            }
        } else if (IsFullWeight(weight)) {
            blendAtom = targetAtom;
            if (spaceRotation) {
                blendRotations[bone] = targetRotations[bone];
            }

            if (meshScale) {
                blendScales[bone] = targetScales[bone];
            }
        } else {
            blendAtom = PerBoneBlendWith(baseAtom, targetAtom, weight);
            if (spaceRotation) {
                blendRotations[bone] = animation_runtime_detail::NormalizeOrIdentity(
                    PerBoneFastLerp(sourceRotations[bone], targetRotations[bone], weight));
            }

            if (meshScale) {
                blendScales[bone] = Lerp(sourceScales[bone], targetScales[bone], weight);
            }
        }

        if (parent >= 0) {
            if (spaceRotation) {
                // local → mesh → local 사슬의 정밀도 손실 때문에 정규화한다(UE와 같다).
                blendAtom.rotation = animation_runtime_detail::NormalizeOrIdentity(
                    blendRotations[parent].Conjugate() * blendRotations[bone]);
            }

            if (meshScale) {
                blendAtom.scale =
                    PerBoneSafeScaleReciprocal(blendScales[parent]) * blendScales[bone];
            }
        }

        out[bone] = blendAtom;
    }

    return Result<void>::Success();
}

} // namespace rocks
