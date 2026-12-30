#include "../PoseMath.h"

#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/Blend/AnimationBlendBoneEntries.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>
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
        EvaluateSharedAnimationClip(bones, required, data_.clips.View(), bindings_,
                                    data_.samples[playback.sample].clip, playback.travel.endSeconds,
                                    extractRootMotion, local, scratch_.component.View(),
                                    scratch_.baseLocal.View());
    }

    Result<void> Curves(const AnimationBlendSamplePlayback& playback, CurveSet& out) noexcept {
        return EvaluateSharedAnimationClipCurves(
            data_.clips.View(), bindings_, data_.samples[playback.sample].clip,
            playback.travel.endSeconds, out, scratch_.baseChannels.curves);
    }

    Result<void> Attributes(const RequiredBones& required,
                            const AnimationBlendSamplePlayback& playback,
                            const AnimationAttributeBlendModeTable* modes,
                            AnimationAttributeSet& out) noexcept {
        return EvaluateSharedAnimationClipAttributes(
            required, data_.clips.View(), bindings_, data_.samples[playback.sample].clip,
            playback.travel.endSeconds, modes, out, scratch_.baseChannels.attributes);
    }

private:
    const AnimationBlendData& data_;
    Span<const ClipBinding> bindings_;
    AnimationBlendScratch& scratch_;
};

// 표본 하나의 본마다의 가중이다(UE BlendPosesTogetherPerBone).
class SampleBoneWeights {
public:
    SampleBoneWeights(const AnimationBlendPlayer& player,
                      const AnimationBlendSamplePlayback& playback,
                      Span<const int32> entries) noexcept
        : total_(playback.weight), boneWeights_(player.BoneWeights(playback.sample)),
          entries_(entries) {
    }

    float Of(uint16 bone) const noexcept {
        if (boneWeights_.IsEmpty() || entries_[bone] == NoAnimationBlendBoneEntry) {
            return total_;
        }

        return boneWeights_[static_cast<usize>(entries_[bone])];
    }

private:
    float total_;
    Span<const float> boneWeights_;
    Span<const int32> entries_;
};

// 전체 가중이 있는 표본의 수다. samples는 가중이 큰 순서다.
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
                                            const PoseSkeleton& bones) noexcept {
    Array<Transform3f>* const poses[] = {&local, &component, &baseLocal};
    for (Array<Transform3f>* pose : poses) {
        if (auto sized = pose->TryResize(bones.BoneCount()); !sized) {
            return sized;
        }
    }

    if (data.boneSpeeds.IsEmpty()) {
        boneEntries.Clear();
    } else if (auto built =
                   BuildAnimationBlendBoneEntries(bones, data.boneSpeeds.View(), boneEntries);
               !built) {
        return built;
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

    if (auto reserved = channels.curves.TryReserve(static_cast<uint32>(curveCount)); !reserved) {
        return reserved;
    }

    return baseChannels.curves.TryReserve(static_cast<uint32>(curveCount));
}

void EvaluateAnimationBlend(const PoseSkeleton& bones, const RequiredBones& required,
                            const AnimationBlendData& data, Span<const ClipBinding> bindings,
                            const AnimationBlendPlayer& player, bool extractRootMotion,
                            Span<Transform3f> out, AnimationBlendScratch& scratch) noexcept {
    using namespace animation_runtime_detail;
    ROCKS_ASSERT(out.Size() == bones.BoneCount() && scratch.local.Size() == bones.BoneCount());
    ROCKS_ASSERT(scratch.boneEntries.Size() == (data.boneSpeeds.IsEmpty() ? 0 : out.Size()));
    // 전체 가중이 0인 표본도 본별 가중이 남아 있으면 들어 있다.
    const Span<const AnimationBlendSamplePlayback> samples = player.Samples();
    ROCKS_ASSERT(!samples.IsEmpty());
    animation_blend_evaluation::SampleEvaluator evaluator(data, bindings, scratch);
    if (samples.Size() == 1) {
        evaluator.Pose(bones, required, extractRootMotion, samples[0], out);
        return;
    }

    // 표본마다 평가한 자세를 바로 더하므로 표본 수와 상관없이 버퍼 하나를 쓴다. 결과는 BlendPoses와
    // 같다.
    const Span<Transform3f> local = scratch.local.View();
    // 메시 공간 가산은 표본의 회전이 이미 메시 공간의 차이값이다.
    const bool usesMeshSpace = data.meshSpaceBoneBlend && !data.boneSpeeds.IsEmpty() &&
                               data.additiveType != AdditiveType::MeshSpaceRotation;
    for (usize index = 0; index < samples.Size(); ++index) {
        const AnimationBlendSamplePlayback& playback = samples[index];
        evaluator.Pose(bones, required, extractRootMotion, playback, local);
        if (usesMeshSpace) {
            ConvertToMeshRotation(bones, local, required.Evaluate());
        }

        const animation_blend_evaluation::SampleBoneWeights weights(player, playback,
                                                                    scratch.boneEntries.View());
        for (const uint16 bone : required.Evaluate()) {
            if (index == 0) {
                out[bone] = OverwriteWeighted(local[bone], weights.Of(bone));
            } else {
                AccumulateShortestRotation(out[bone], local[bone], weights.Of(bone));
            }
        }
    }

    const auto normalize = [&]() noexcept {
        for (const uint16 bone : required.Evaluate()) {
            out[bone].rotation = NormalizeOrIdentity(out[bone].rotation);
        }
    };
    normalize();
    if (usesMeshSpace) {
        ConvertMeshRotationToLocal(bones, out, required.Evaluate());
        normalize();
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
        if (auto evaluated = evaluator.Curves(samples[index], scratch.channels.curves);
            !evaluated) {
            return evaluated;
        }

        if (auto added = AccumulateCurves(out, scratch.channels.curves, samples[index].weight);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> EvaluateAnimationBlendAttributes(
    const RequiredBones& required, const AnimationBlendData& data, Span<const ClipBinding> bindings,
    const AnimationBlendPlayer& player, const AnimationAttributeBlendModeTable* modes,
    AnimationAttributeSet& out, AnimationBlendScratch& scratch) noexcept {
    // 전체 가중이 0인 표본도 본별 가중이 남아 있으면 섞는다. 자세와 같다.
    const Span<const AnimationBlendSamplePlayback> samples = player.Samples();
    ROCKS_ASSERT(!samples.IsEmpty());
    animation_blend_evaluation::SampleEvaluator evaluator(data, bindings, scratch);
    if (samples.Size() == 1) {
        return evaluator.Attributes(required, samples[0], modes, out);
    }

    const auto weightsOf = [&](const AnimationBlendSamplePlayback& playback) noexcept {
        return animation_blend_evaluation::SampleBoneWeights(player, playback,
                                                             scratch.boneEntries.View());
    };
    AnimationAttributeBlender& blender = scratch.attributeBlender;
    AnimationAttributeSet& sample = scratch.channels.attributes;
    blender.Begin();
    for (const AnimationBlendSamplePlayback& playback : samples) {
        if (auto evaluated = evaluator.Attributes(required, playback, modes, sample); !evaluated) {
            return evaluated;
        }

        const auto weights = weightsOf(playback);
        if (auto added = blender.TryAdd(
                sample, [&weights](uint16 bone) noexcept { return weights.Of(bone); });
            !added) {
            return added;
        }
    }

    const auto totalOf = [&](uint16 bone) noexcept {
        double total = 0.0;
        for (const AnimationBlendSamplePlayback& playback : samples) {
            total += AnimationAttributeBlender::CountedWeight(weightsOf(playback).Of(bone));
        }

        return total;
    };
    return blender.TryFinish(totalOf, out);
}

} // namespace rocks
