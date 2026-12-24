#include "../PoseMath.h"

#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace animation_composition_detail {

// 슬롯 하나의 평가다. 가산이 아닌 재생을 바탕과 블렌드한 뒤 가산 재생을 더한다.
class AnimationSlotEvaluator {
public:
    AnimationSlotEvaluator(const PoseSkeleton& bones, const RequiredBones& required,
                           bool extractRootMotion, AnimationSlotScratch& scratch) noexcept
        : bones_(bones), required_(required), extractRootMotion_(extractRootMotion),
          scratch_(scratch) {
    }

    // 가중 합을 구하고 작업 버퍼를 잡는다.
    Result<void> Prepare(Span<const AnimationSlotPlayback> playbacks) noexcept;

    // 가산이 아닌 재생과 바탕을 블렌드한다.
    Result<void> Blend(Span<const AnimationSlotPlayback> playbacks, Span<const Transform3f> source,
                       const CurveSet& sourceCurves, Span<Transform3f> out,
                       CurveSet& outCurves) noexcept;

    // 가산 재생을 순서대로 out에 더한다.
    Result<void> AddAdditives(Span<const AnimationSlotPlayback> playbacks, Span<Transform3f> out,
                              CurveSet& outCurves) noexcept;

private:
    // 세그먼트가 없는 트랙은 슬롯을 쓰지 않는 것과 같다(UE UAnimMontage::IsValidSlot).
    static bool UsesSlot(const AnimationSlotPlayback& playback) noexcept {
        return !playback.composition->tracks[playback.track].segments.IsEmpty();
    }

    static AdditiveType Additive(const AnimationSlotPlayback& playback) noexcept {
        return playback.composition->tracks[playback.track].additiveType;
    }

    // 합이 1을 넘지 않게 나눈 가중이다.
    float Weight(const AnimationSlotPlayback& playback) const noexcept {
        return totalWeight_ > 1.0f ? playback.weight / totalWeight_ : playback.weight;
    }

    // 작업 버퍼의 at번째 pose다.
    Span<Transform3f> PoseAt(usize at) const noexcept {
        return scratch_.poses.View().Slice(at * bones_.BoneCount(), bones_.BoneCount());
    }

    // 재생 하나의 pose와 커브를 작업 버퍼의 at번째에 쓴다.
    Result<void> Evaluate(const AnimationSlotPlayback& playback, usize at) noexcept;
    Result<void> EvaluateClip(const AnimationSlotPlayback& playback,
                              const AnimationCompositionClipPosition& position,
                              Span<Transform3f> local, CurveSet& curves) noexcept;

    const PoseSkeleton& bones_;
    const RequiredBones& required_;
    bool extractRootMotion_ = false;
    AnimationSlotScratch& scratch_;
    float totalWeight_ = 0.0f;
};

Result<void> AnimationSlotEvaluator::Prepare(Span<const AnimationSlotPlayback> playbacks) noexcept {
    // 가산 재생은 하나씩 더하므로 버퍼 하나를 돌려 쓴다.
    usize blended = 0;
    totalWeight_ = 0.0f;
    for (const AnimationSlotPlayback& playback : playbacks) {
        ROCKS_ASSERT(playback.composition != nullptr && playback.binding != nullptr);
        ROCKS_ASSERT(playback.track < playback.composition->tracks.Size());
        ROCKS_ASSERT(math::IsFinite(playback.weight) && playback.weight >= 0.0f);
        if (!UsesSlot(playback)) {
            continue;
        }

        totalWeight_ += playback.weight;
        blended += Additive(playback) == AdditiveType::None ? 1 : 0;
    }

    const usize poseCount = math::Max<usize>(blended, 1);
    const usize boneCount = bones_.BoneCount();
    if (scratch_.poses.Size() < poseCount * boneCount) {
        if (auto sized = scratch_.poses.TryResize(poseCount * boneCount); !sized) {
            return sized;
        }
    }

    if (auto sized = scratch_.component.TryResize(boneCount); !sized) {
        return sized;
    }

    if (auto sized = scratch_.baseLocal.TryResize(boneCount); !sized) {
        return sized;
    }

    while (scratch_.curves.Size() < poseCount) {
        if (auto added = scratch_.curves.TryPushBack(CurveSet(scratch_.curves.GetAllocator()));
            !added) {
            return added;
        }
    }

    // 바탕까지 넣는다.
    if (auto reserved = scratch_.blendPoses.TryReserve(blended + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = scratch_.blendCurves.TryReserve(blended + 1); !reserved) {
        return reserved;
    }

    return scratch_.blendWeights.TryReserve(blended + 1);
}

Result<void> AnimationSlotEvaluator::Blend(Span<const AnimationSlotPlayback> playbacks,
                                           Span<const Transform3f> source,
                                           const CurveSet& sourceCurves, Span<Transform3f> out,
                                           CurveSet& outCurves) noexcept {
    scratch_.blendPoses.Clear();
    scratch_.blendCurves.Clear();
    scratch_.blendWeights.Clear();
    float sourceWeight = 1.0f;
    for (const AnimationSlotPlayback& playback : playbacks) {
        const float weight = Weight(playback);
        if (!UsesSlot(playback) || Additive(playback) != AdditiveType::None) {
            continue;
        }

        sourceWeight -= weight;
        if (!animation_runtime_detail::IsRelevantWeight(weight)) {
            continue;
        }

        const usize at = scratch_.blendPoses.Size();
        if (auto evaluated = Evaluate(playback, at); !evaluated) {
            return evaluated;
        }

        // Prepare가 용량을 잡았다.
        (void)scratch_.blendPoses.TryPushBack(PoseAt(at));
        (void)scratch_.blendCurves.TryPushBack(&scratch_.curves[at]);
        (void)scratch_.blendWeights.TryPushBack(weight);
    }

    if (scratch_.blendPoses.IsEmpty()) {
        for (const uint16 bone : required_.Evaluate()) {
            out[bone] = source[bone];
        }

        return OverrideCurves(outCurves, sourceCurves);
    }

    // 바탕은 UE처럼 마지막에 더한다. 회전의 반구가 첫 pose를 따르기 때문이다.
    if (animation_runtime_detail::IsRelevantWeight(sourceWeight)) {
        (void)scratch_.blendPoses.TryPushBack(source);
        (void)scratch_.blendCurves.TryPushBack(&sourceCurves);
        (void)scratch_.blendWeights.TryPushBack(sourceWeight);
    }

    BlendPoses(scratch_.blendPoses.View(), scratch_.blendWeights.View(), required_.Evaluate(), out);
    return BlendCurves(scratch_.blendCurves.View(), scratch_.blendWeights.View(), outCurves);
}

Result<void> AnimationSlotEvaluator::AddAdditives(Span<const AnimationSlotPlayback> playbacks,
                                                  Span<Transform3f> out,
                                                  CurveSet& outCurves) noexcept {
    for (const AnimationSlotPlayback& playback : playbacks) {
        const AdditiveType type = Additive(playback);
        const float weight = Weight(playback);
        if (!UsesSlot(playback) || type == AdditiveType::None ||
            !animation_runtime_detail::IsRelevantWeight(weight)) {
            continue;
        }

        if (auto evaluated = Evaluate(playback, 0); !evaluated) {
            return evaluated;
        }

        AccumulateAdditive(bones_, out, PoseAt(0), weight, type, required_.Evaluate());
        if (auto added = AccumulateCurves(outCurves, scratch_.curves[0], weight); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationSlotEvaluator::Evaluate(const AnimationSlotPlayback& playback,
                                              usize at) noexcept {
    const AnimationCompositionData& composition = *playback.composition;
    CurveSet& curves = scratch_.curves[at];
    curves.Clear();
    const Optional<AnimationCompositionClipPosition> position = FindAnimationCompositionClip(
        composition.tracks[playback.track], playback.position, playback.atSectionEnd);
    // 세그먼트가 없는 트랙은 앞에서 건너뛰었다.
    ROCKS_ASSERT(position);
    if (auto evaluated = EvaluateClip(playback, *position, PoseAt(at), curves); !evaluated) {
        return evaluated;
    }

    // 같은 이름이면 컴포지션의 커브가 클립의 커브를 덮는다(UE Combine).
    for (const ClipCurve& curve : composition.curves) {
        if (auto set = curves.TrySet(curve.name, curve.curve.Evaluate(playback.position)); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationSlotEvaluator::EvaluateClip(const AnimationSlotPlayback& playback,
                                                  const AnimationCompositionClipPosition& position,
                                                  Span<Transform3f> local,
                                                  CurveSet& curves) noexcept {
    const AnimationCompositionData& composition = *playback.composition;
    const uint32 index = composition.tracks[playback.track].segments[position.segment].clip;
    const AnimationClipData& clip = *composition.clips[index].data;
    const ClipBinding& binding = playback.binding->clips[index];
    ClipPoseContext context;
    // 쓰는 범위의 끝은 클립 길이를 허용 오차만큼 넘을 수 있다. 커브는 넘은 시간을 외삽하므로
    // 자른다.
    context.seconds = math::Min(position.seconds, static_cast<double>(clip.playLength));
    context.interpolation = clip.interpolation;
    context.rootMotion = clip.rootMotion;
    context.extractRootMotion = extractRootMotion_;
    if (clip.additiveType == AdditiveType::None) {
        EvaluateClipPose(bones_, binding, clip.playback, required_, context, local,
                         scratch_.component.View());
        return EvaluateClipCurveSet(clip.playback, context.seconds, curves);
    }

    // 유효하지 않은 가산 입력은 항등과 빈 커브가 된다. 알리는 일은 재생하는 쪽이 한 번 한다.
    const AdditiveClipInput input =
        AnimationCompositionAdditiveInput(composition, *playback.binding, index);
    (void)EvaluateAdditiveClipPose(bones_, binding, clip.playback, required_, context, input, local,
                                   scratch_.component.View(), scratch_.baseLocal.View());
    return EvaluateAdditiveClipCurves(clip.playback, context.seconds, input, curves,
                                      scratch_.baseCurves);
}

} // namespace animation_composition_detail

Result<void> EvaluateAnimationSlot(const PoseSkeleton& bones, const RequiredBones& required,
                                   Span<const AnimationSlotPlayback> playbacks,
                                   bool extractRootMotion, Span<const Transform3f> source,
                                   const CurveSet& sourceCurves, Span<Transform3f> out,
                                   CurveSet& outCurves, AnimationSlotScratch& scratch) noexcept {
    ROCKS_ASSERT(source.Size() == bones.BoneCount() && out.Size() == bones.BoneCount());
    ROCKS_ASSERT(source.Data() != out.Data() && &sourceCurves != &outCurves);
    animation_composition_detail::AnimationSlotEvaluator evaluator(bones, required,
                                                                   extractRootMotion, scratch);
    if (auto prepared = evaluator.Prepare(playbacks); !prepared) {
        return prepared;
    }

    if (auto blended = evaluator.Blend(playbacks, source, sourceCurves, out, outCurves); !blended) {
        return blended;
    }

    return evaluator.AddAdditives(playbacks, out, outCurves);
}

} // namespace rocks
