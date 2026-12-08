#include "AdditiveBase.h"
#include "ClipEvaluationMode.h"
#include <Animation/ClipSource.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

double ClampUnit(double value) noexcept {
    return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
}

// UE GetSequencePose: 길이 × clamp(frame / 키 수, 0, 1).
double SequenceFrameSeconds(const ClipPlayback& playback, int32 frame) noexcept {
    if (playback.sampleCount == 0) {
        return 0.0;
    }

    return playback.Length() *
           ClampUnit(static_cast<double>(frame) / static_cast<double>(playback.sampleCount));
}

// root 트랙 표본(없으면 스켈레톤 기준 root)이다(UE ExtractRootTrackTransform — RequiredBones 없음).
Transform3f RootTrackSample(const ClipBinding& binding, const ClipPlayback& playback,
                            double seconds, ClipInterpolation interpolation) noexcept {
    if (binding.RootTrack() < 0) {
        return binding.RootReference();
    }

    return SampleClipPlayback(playback, static_cast<uint32>(binding.RootTrack()), seconds,
                              interpolation);
}

// UE FRootMotionReset::ResetRootBoneForRootMotion(bIsValidAdditive): 쿠킹 데이터의 additive root
// 고정이다. FirstFrame은 시간 0의 차이값 root, Zero는 additive 항등, RefPose는 메시 기준 root에서
// scale 1을 뺀 값이다.
Transform3f AdditiveLockedRoot(const PoseSkeleton& bones, const ClipBinding& binding,
                               const ClipPlayback& playback, const ClipPoseContext& context,
                               const AdditiveClipInput& input) noexcept {
    Transform3f locked = bones.ReferenceLocal()[0];
    switch (context.rootMotion.rootLock) {
    case RootMotionRootLock::FirstFrame:
        return animation_runtime_detail::AdditiveRootSample(binding, playback, 0.0, context, input);
    case RootMotionRootLock::Zero:
        locked = Transform3f::Identity();
        break;
    case RootMotionRootLock::RefPose:
        break;
    }

    locked.scale = locked.scale - Vec3::One();
    return locked;
}

} // namespace

namespace animation_runtime_detail {

double AdditiveBaseSeconds(const AdditiveClipInput& input, const ClipPlayback& target,
                           double targetSeconds) noexcept {
    switch (input.basePose) {
    case AdditiveBasePose::Scaled: {
        ROCKS_ASSERT(input.basePlayback != nullptr);
        const double targetLength = target.Length();
        const double fraction = targetLength > 0.0 ? ClampUnit(targetSeconds / targetLength) : 0.0;
        return input.basePlayback->Length() * fraction;
    }
    case AdditiveBasePose::Frame:
        ROCKS_ASSERT(input.basePlayback != nullptr);
        return SequenceFrameSeconds(*input.basePlayback, input.basePoseFrame);
    case AdditiveBasePose::LocalFrame:
        return SequenceFrameSeconds(target, input.basePoseFrame);
    case AdditiveBasePose::None:
    case AdditiveBasePose::RefPose:
        break;
    }

    return 0.0;
}

Transform3f AdditiveRootSample(const ClipBinding& binding, const ClipPlayback& playback,
                               double seconds, const ClipPoseContext& context,
                               const AdditiveClipInput& input) noexcept {
    Transform3f target = RootTrackSample(binding, playback, seconds, context.interpolation);
    Transform3f base = binding.RootReference();
    if (input.basePose != AdditiveBasePose::RefPose) {
        const bool localFrame = input.basePose == AdditiveBasePose::LocalFrame;
        base = RootTrackSample(localFrame ? binding : *input.baseBinding,
                               localFrame ? playback : *input.basePlayback,
                               AdditiveBaseSeconds(input, playback, seconds),
                               localFrame ? context.interpolation : input.baseInterpolation);
    }

    constexpr uint16 RootBone[] = {0};
    ConvertToAdditive(Span<Transform3f>(&target, 1), Span<const Transform3f>(&base, 1), RootBone);
    return target;
}

} // namespace animation_runtime_detail

bool IsValidAdditive(const AdditiveClipInput& input) noexcept {
    if (input.type == AdditiveType::None) {
        return false;
    }

    const bool hasBaseClip = input.baseBinding != nullptr && input.basePlayback != nullptr;
    switch (input.basePose) {
    case AdditiveBasePose::RefPose:
        return true;
    case AdditiveBasePose::Scaled:
        return hasBaseClip;
    case AdditiveBasePose::Frame:
        return hasBaseClip && input.basePoseFrame >= 0;
    case AdditiveBasePose::LocalFrame:
        return input.basePoseFrame >= 0;
    case AdditiveBasePose::None:
        break;
    }

    return false;
}

bool EvaluateAdditiveClipPose(const PoseSkeleton& bones, const ClipBinding& binding,
                              const ClipPlayback& playback, const RequiredBones& required,
                              const ClipPoseContext& context, const AdditiveClipInput& input,
                              Span<Transform3f> local, Span<Transform3f> component,
                              Span<Transform3f> baseLocal) noexcept {
    using animation_runtime_detail::ClipEvaluationMode;
    ROCKS_ASSERT(input.type != AdditiveType::None);
    ROCKS_ASSERT(local.Size() == bones.BoneCount() && baseLocal.Size() == bones.BoneCount());
    const Span<const uint16> evaluate = required.Evaluate();
    if (!IsValidAdditive(input)) {
        // UE ResetToAdditiveIdentity: 적용해도 pose가 바뀌지 않는 값이다.
        for (const uint16 bone : evaluate) {
            local[bone] = Transform3f(Quat::Identity(), Vec3::Zero(), Vec3::Zero());
        }

        return false;
    }

    // bake 단계: 대상·기준을 스켈레톤 기준·리타깃 없이 평가해 차이값을 만든다.
    animation_runtime_detail::EvaluateClipPoseWithMode(bones, binding, playback, required, context,
                                                       ClipEvaluationMode::AdditiveBake, local,
                                                       component);
    if (input.basePose == AdditiveBasePose::RefPose) {
        const Span<const Transform3f> reference = bones.SkeletonReferenceLocal();
        for (const uint16 bone : evaluate) {
            baseLocal[bone] = reference[bone];
        }
    } else {
        const bool localFrame = input.basePose == AdditiveBasePose::LocalFrame;
        ClipPoseContext baseContext;
        baseContext.seconds =
            animation_runtime_detail::AdditiveBaseSeconds(input, playback, context.seconds);
        baseContext.interpolation = localFrame ? context.interpolation : input.baseInterpolation;
        baseContext.rootMotion = localFrame ? context.rootMotion : input.baseRootMotion;
        animation_runtime_detail::EvaluateClipPoseWithMode(
            bones, localFrame ? binding : *input.baseBinding,
            localFrame ? playback : *input.basePlayback, required, baseContext,
            ClipEvaluationMode::AdditiveBake, baseLocal, component);
    }

    if (input.type == AdditiveType::MeshSpaceRotation) {
        ConvertToMeshRotation(bones, local, evaluate);
        ConvertToMeshRotation(bones, baseLocal, evaluate);
    }

    ConvertToAdditive(local, baseLocal, evaluate);

    // 재생 단계(UE 쿠킹 additive 재생): AnimationScaled 본만 차이 이동에 길이 비를 곱한다
    // (AnimationRelative는 차이에서 지워지고 OrientAndScale은 additive에 하지 않는다 —
    // AnimationDecompression.cpp:121–147). bake 결과는 스켈레톤 본 전부의 트랙이라 대상 클립에
    // 트랙이 없는 본도 곱한다.
    for (const uint16 bone : evaluate) {
        if (bones.RetargetMode(bone) == BoneTranslationRetarget::AnimationScaled) {
            local[bone].translation =
                local[bone].translation * binding.ScaledTranslationRatio(bone);
        }
    }

    const bool lockRoot = (context.extractRootMotion && context.rootMotion.enable) ||
                          context.rootMotion.forceRootLock;
    if (lockRoot && required.Contains(0)) {
        local[0] = AdditiveLockedRoot(bones, binding, playback, context, input);
    }

    return true;
}

Result<void> EvaluateAdditiveClipCurves(const ClipPlayback& playback, double seconds,
                                        const AdditiveClipInput& input, CurveSet& out,
                                        CurveSet& baseScratch) noexcept {
    ROCKS_ASSERT(input.type != AdditiveType::None);
    ROCKS_ASSERT(&out != &baseScratch);
    if (!IsValidAdditive(input)) {
        out.Clear();
        return Result<void>::Success();
    }

    if (auto evaluated = EvaluateClipCurveSet(playback, seconds, out); !evaluated) {
        return evaluated;
    }

    // RefPose 기준은 커브가 없다(UE GetAdditiveBasePose는 pose만 기준으로 바꾼다).
    if (input.basePose == AdditiveBasePose::RefPose) {
        return Result<void>::Success();
    }

    const bool localFrame = input.basePose == AdditiveBasePose::LocalFrame;
    const double baseSeconds =
        animation_runtime_detail::AdditiveBaseSeconds(input, playback, seconds);
    if (auto evaluated = EvaluateClipCurveSet(localFrame ? playback : *input.basePlayback,
                                              baseSeconds, baseScratch);
        !evaluated) {
        return evaluated;
    }

    return ConvertCurvesToAdditive(out, baseScratch);
}

} // namespace rocks
