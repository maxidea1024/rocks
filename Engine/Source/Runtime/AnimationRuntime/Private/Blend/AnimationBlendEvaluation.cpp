#include "../PoseMath.h"

#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {
namespace animation_blend_evaluation {

// 표본을 하나씩 평가한다.
class SampleEvaluator {
public:
    SampleEvaluator(const AnimationBlendData& data, Span<const ClipBinding> bindings,
                    AnimationBlendScratch& scratch) noexcept
        : data_(data), bindings_(bindings), scratch_(scratch) {
        ROCKS_ASSERT(bindings.Size() == data.clips.Size());
    }

    void Pose(const PoseSkeleton& bones, const RequiredBones& required, bool extractRootMotion,
              const AnimationBlendSamplePlayback& playback, Span<Transform3f> local) noexcept {
        const uint32 index = data_.samples[playback.sample].clip;
        const AnimationClipData& clip = *data_.clips[index].data;
        ClipPoseContext context;
        context.seconds = playback.travel.endSeconds;
        context.interpolation = clip.interpolation;
        context.rootMotion = clip.rootMotion;
        context.extractRootMotion = extractRootMotion;
        if (clip.additiveType == AdditiveType::None) {
            EvaluateClipPose(bones, bindings_[index], clip.playback, required, context, local,
                             scratch_.component.View());
            return;
        }

        // 기준 클립이 없으면 항등이다. 알리는 일은 재생하는 쪽이 한 번 한다.
        (void)EvaluateAdditiveClipPose(
            bones, bindings_[index], clip.playback, required, context,
            SharedAnimationClipAdditiveInput(data_.clips.View(), bindings_, index), local,
            scratch_.component.View(), scratch_.baseLocal.View());
    }

    Result<void> Curves(const AnimationBlendSamplePlayback& playback, CurveSet& out) noexcept {
        const uint32 index = data_.samples[playback.sample].clip;
        const AnimationClipData& clip = *data_.clips[index].data;
        if (clip.additiveType == AdditiveType::None) {
            return EvaluateClipCurveSet(clip.playback, playback.travel.endSeconds, out);
        }

        return EvaluateAdditiveClipCurves(
            clip.playback, playback.travel.endSeconds,
            SharedAnimationClipAdditiveInput(data_.clips.View(), bindings_, index), out,
            scratch_.baseCurves);
    }

private:
    const AnimationBlendData& data_;
    Span<const ClipBinding> bindings_;
    AnimationBlendScratch& scratch_;
};

// 가중이 있는 표본의 수다. samples는 가중이 큰 순서다.
usize CountRelevant(Span<const AnimationBlendSamplePlayback> samples) noexcept {
    usize count = 0;
    while (count < samples.Size() &&
           animation_runtime_detail::IsRelevantWeight(samples[count].weight)) {
        ++count;
    }

    // 가중의 합이 1이므로 가장 큰 가중은 0이 아니다.
    ROCKS_ASSERT(count > 0);
    return count;
}

} // namespace animation_blend_evaluation

Result<void> AnimationBlendScratch::Prepare(const AnimationBlendData& data,
                                            usize boneCount) noexcept {
    Array<Transform3f>* const poses[] = {&local, &component, &baseLocal};
    for (Array<Transform3f>* pose : poses) {
        if (auto sized = pose->TryResize(boneCount); !sized) {
            return sized;
        }
    }

    usize curveCount = 0;
    for (const SharedAnimationClip& clip : data.clips) {
        curveCount = math::Max(curveCount, clip.data->playback.curves.Size());
        // 가산 커브는 기준 클립의 이름을 더 가질 수 있다.
        if (clip.baseClip != NoSharedAnimationClip) {
            curveCount =
                math::Max(curveCount, clip.data->playback.curves.Size() +
                                          data.clips[clip.baseClip].data->playback.curves.Size());
        }
    }

    if (auto reserved = curves.TryReserve(static_cast<uint32>(curveCount)); !reserved) {
        return reserved;
    }

    return baseCurves.TryReserve(static_cast<uint32>(curveCount));
}

void EvaluateAnimationBlend(const PoseSkeleton& bones, const RequiredBones& required,
                            const AnimationBlendData& data, Span<const ClipBinding> bindings,
                            const AnimationBlendPlayer& player, bool extractRootMotion,
                            Span<Transform3f> out, AnimationBlendScratch& scratch) noexcept {
    using namespace animation_runtime_detail;
    ROCKS_ASSERT(out.Size() == bones.BoneCount() && scratch.local.Size() == bones.BoneCount());
    const Span<const AnimationBlendSamplePlayback> samples = player.Samples();
    const usize count = animation_blend_evaluation::CountRelevant(samples);
    animation_blend_evaluation::SampleEvaluator evaluator(data, bindings, scratch);
    if (count == 1) {
        evaluator.Pose(bones, required, extractRootMotion, samples[0], out);
        return;
    }

    // 표본마다 평가한 자세를 바로 더하므로 표본 수와 상관없이 버퍼 하나를 쓴다. 결과는 BlendPoses와
    // 같다.
    const Span<Transform3f> local = scratch.local.View();
    for (usize index = 0; index < count; ++index) {
        evaluator.Pose(bones, required, extractRootMotion, samples[index], local);
        const float weight = samples[index].weight;
        for (const uint16 bone : required.Evaluate()) {
            if (index == 0) {
                out[bone] = OverwriteWeighted(local[bone], weight);
            } else {
                AccumulateShortestRotation(out[bone], local[bone], weight);
            }
        }
    }

    for (const uint16 bone : required.Evaluate()) {
        out[bone].rotation = NormalizeOrIdentity(out[bone].rotation);
    }
}

Result<void> EvaluateAnimationBlendCurves(const AnimationBlendData& data,
                                          Span<const ClipBinding> bindings,
                                          const AnimationBlendPlayer& player, CurveSet& out,
                                          AnimationBlendScratch& scratch) noexcept {
    const Span<const AnimationBlendSamplePlayback> samples = player.Samples();
    const usize count = animation_blend_evaluation::CountRelevant(samples);
    animation_blend_evaluation::SampleEvaluator evaluator(data, bindings, scratch);
    out.Clear();
    if (count == 1) {
        return evaluator.Curves(samples[0], out);
    }

    for (usize index = 0; index < count; ++index) {
        if (auto evaluated = evaluator.Curves(samples[index], scratch.curves); !evaluated) {
            return evaluated;
        }

        if (auto added = AccumulateCurves(out, scratch.curves, samples[index].weight); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
