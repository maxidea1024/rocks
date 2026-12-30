#include "ClipEvaluationMode.h"
#include "PoseMath.h"
#include <Animation/ClipSource.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

bool NearlyZero(const Vec3& value, float tolerance) noexcept {
    return math::Abs(value.x) <= tolerance && math::Abs(value.y) <= tolerance &&
           math::Abs(value.z) <= tolerance;
}

// 트랙 본의 리타깃이다(Docs/Design/AnimationRuntime 5.2절 3).
void ApplyRetarget(const ClipTrackBinding& entry, Transform3f& value) noexcept {
    switch (entry.mode) {
    case BoneTranslationRetarget::AnimationScaled:
        value.translation = value.translation * entry.translationScale;
        break;
    case BoneTranslationRetarget::AnimationRelative:
        value.rotation =
            animation_runtime_detail::NormalizeOrIdentity(value.rotation * entry.rotationDelta);
        value.translation = value.translation + entry.translationDelta;
        value.scale = value.scale * entry.scaleFactor;
        break;
    case BoneTranslationRetarget::OrientAndScale:
        value.translation =
            NearlyZero(value.translation - entry.sourceTranslation,
                       static_cast<float>(animation_runtime_detail::OrientAndScalePrecision))
                ? entry.targetTranslation
                : entry.orientRotation.RotateVector(value.translation) * entry.translationScale;
        break;
    case BoneTranslationRetarget::Animation:
    case BoneTranslationRetarget::Skeleton:
        break;
    }
}

// UE FRootMotionReset::ResetRootBoneForRootMotion(non-additive).
Transform3f LockedRoot(const PoseSkeleton& bones, const ClipBinding& binding,
                       const ClipPlayback& playback, const ClipPoseContext& context,
                       animation_runtime_detail::ClipEvaluationMode mode) noexcept {
    const Transform3f& reference =
        mode == animation_runtime_detail::ClipEvaluationMode::AdditiveBake
            ? bones.SkeletonReferenceLocal()[0]
            : bones.ReferenceLocal()[0];
    switch (context.rootMotion.rootLock) {
    case RootMotionRootLock::FirstFrame:
        if (binding.RootTrack() < 0) {
            return reference;
        }

        return SampleClipPlayback(playback, static_cast<uint32>(binding.RootTrack()), 0.0,
                                  context.interpolation);
    case RootMotionRootLock::Zero:
        return Transform3f::Identity();
    case RootMotionRootLock::RefPose:
        break;
    }

    return reference;
}

} // namespace

namespace animation_runtime_detail {

void EvaluateClipPoseWithMode(const PoseSkeleton& bones, const ClipBinding& binding,
                              const ClipPlayback& playback, const RequiredBones& required,
                              const ClipPoseContext& context, ClipEvaluationMode mode,
                              Span<Transform3f> local, Span<Transform3f> component) noexcept {
    ROCKS_ASSERT(local.Size() == bones.BoneCount() && component.Size() == bones.BoneCount() &&
                 binding.BoneCount() == bones.BoneCount() &&
                 binding.TrackCount() == playback.tracks.Size());
    const bool additiveBake = mode == ClipEvaluationMode::AdditiveBake;
    const Span<const uint16> evaluate = required.Evaluate();
    if (additiveBake) {
        const Span<const Transform3f> reference = bones.SkeletonReferenceLocal();
        for (const uint16 bone : evaluate) {
            local[bone] = reference[bone];
        }
    } else {
        ResetToReferencePose(bones, evaluate, local);
    }

    for (uint32 track = 0; track < binding.TrackCount(); ++track) {
        const ClipTrackBinding& entry = binding.Track(track);
        if (entry.bone < 0 || !required.Contains(static_cast<uint32>(entry.bone))) {
            continue;
        }

        Transform3f& value = local[entry.bone];
        const Transform3f sampled =
            SampleClipPlayback(playback, track, context.seconds, context.interpolation);
        value.rotation = sampled.rotation;
        value.scale = sampled.scale;
        // UE는 Skeleton 방식의 이동을 뽑지 않는다(기준 이동이 남는다).
        if (entry.mode != BoneTranslationRetarget::Skeleton) {
            value.translation = sampled.translation;
        }

        // additive bake는 리타깃하지 않는다(7.6.3절 — UE 쿠킹 데이터의 additive는 재생 때
        // AnimationScaled만 차이값에 적용한다).
        if (entry.retarget && !additiveBake) {
            ApplyRetarget(entry, value);
        }
    }

    // additive bake는 bake처럼 root motion을 뽑지 않는 평가다(forceRootLock만 고정한다).
    const bool lockRoot =
        (!additiveBake && context.extractRootMotion && context.rootMotion.enable) ||
        context.rootMotion.forceRootLock;
    if (lockRoot && required.Contains(0)) {
        local[0] = LockedRoot(bones, binding, playback, context, mode);
    }

    // 애니메이션된 가상 본: 평가 목록의 원본 본 component를 채운 뒤 가상 본을 순서대로.
    const Span<const PoseVirtualBone> virtualBones = bones.VirtualBones();
    bool componentReady = false;
    for (const PoseVirtualBone& virtualBone : virtualBones) {
        if (!required.Contains(virtualBone.bone)) {
            continue;
        }

        if (!componentReady) {
            usize rawCount = 0;
            while (rawCount < evaluate.Size() && evaluate[rawCount] < bones.RawBoneCount()) {
                ++rawCount;
            }

            FillComponentSpace(bones, local, evaluate.Left(rawCount), component);
            componentReady = true;
        }

        // 원본은 가상 본의 부모라 늘 평가 목록에 있다. 대상이 숨김 제거로 빠졌으면 가상 본은 기준
        // local 그대로다(3.4절 — UE도 원본·대상·가상 본이 모두 있을 때만 계산한다).
        const Transform3f& source = component[virtualBone.source];
        if (required.Contains(virtualBone.target)) {
            local[virtualBone.bone] = component[virtualBone.target].RelativeToDiscardShear(source);
        }

        component[virtualBone.bone] =
            Transform3f::MultiplyDiscardShear(local[virtualBone.bone], source);
    }
}

} // namespace animation_runtime_detail

void EvaluateClipPose(const PoseSkeleton& bones, const ClipBinding& binding,
                      const ClipPlayback& playback, const RequiredBones& required,
                      const ClipPoseContext& context, Span<Transform3f> local,
                      Span<Transform3f> component) noexcept {
    animation_runtime_detail::EvaluateClipPoseWithMode(
        bones, binding, playback, required, context,
        animation_runtime_detail::ClipEvaluationMode::Playback, local, component);
}

void EvaluateClipCurves(const ClipPlayback& playback, double seconds, Span<float> values) noexcept {
    ROCKS_ASSERT(values.Size() == playback.curves.Size());
    const float time = static_cast<float>(seconds);
    for (usize curve = 0; curve < playback.curves.Size(); ++curve) {
        values[curve] = playback.curves[curve].curve.Evaluate(time);
    }
}

} // namespace rocks
