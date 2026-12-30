#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/RootMotion.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>
#include <Core/Assert.h>

namespace rocks {

void EvaluateSharedAnimationClip(const PoseSkeleton& bones, const RequiredBones& required,
                                 Span<const SharedAnimationClip> clips,
                                 Span<const ClipBinding> bindings, uint32 clip, double seconds,
                                 bool extractRootMotion, Span<Transform3f> out,
                                 Span<Transform3f> component,
                                 Span<Transform3f> baseLocal) noexcept {
    ROCKS_ASSERT(clip < clips.Size() && bindings.Size() == clips.Size());
    const AnimationClipData& data = *clips[clip].data;
    ClipPoseContext context;
    context.seconds = seconds;
    context.interpolation = data.interpolation;
    context.rootMotion = data.rootMotion;
    context.extractRootMotion = extractRootMotion;
    if (data.additiveType == AdditiveType::None) {
        EvaluateClipPose(bones, bindings[clip], data.playback, required, context, out, component);
        return;
    }

    (void)EvaluateAdditiveClipPose(bones, bindings[clip], data.playback, required, context,
                                   SharedAnimationClipAdditiveInput(clips, bindings, clip), out,
                                   component, baseLocal);
}

Result<void> EvaluateSharedAnimationClipCurves(Span<const SharedAnimationClip> clips,
                                               Span<const ClipBinding> bindings, uint32 clip,
                                               double seconds, CurveSet& out,
                                               CurveSet& baseScratch) noexcept {
    ROCKS_ASSERT(clip < clips.Size() && bindings.Size() == clips.Size());
    const AnimationClipData& data = *clips[clip].data;
    if (data.additiveType == AdditiveType::None) {
        return EvaluateClipCurveSet(data.playback, seconds, out);
    }

    return EvaluateAdditiveClipCurves(data.playback, seconds,
                                      SharedAnimationClipAdditiveInput(clips, bindings, clip), out,
                                      baseScratch);
}

Transform3f ExtractSharedAnimationClipRootMotion(Span<const SharedAnimationClip> clips,
                                                 Span<const ClipBinding> bindings, uint32 clip,
                                                 const ClipTravel& travel) noexcept {
    ROCKS_ASSERT(clip < clips.Size() && bindings.Size() == clips.Size());
    const AnimationClipData& data = *clips[clip].data;
    ClipPoseContext context;
    context.interpolation = data.interpolation;
    context.rootMotion = data.rootMotion;
    if (data.additiveType == AdditiveType::None) {
        return ExtractRootMotion(bindings[clip], data.playback, context, travel);
    }

    const AdditiveClipInput additive = SharedAnimationClipAdditiveInput(clips, bindings, clip);
    return ExtractRootMotion(bindings[clip], data.playback, context, travel, &additive);
}

} // namespace rocks
