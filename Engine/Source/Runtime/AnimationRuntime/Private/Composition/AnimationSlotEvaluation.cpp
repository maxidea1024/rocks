#include "../PoseMath.h"

#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/Composition/AnimationSlotWeights.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace animation_composition_detail {

// 슬롯 하나의 평가다. 가산이 아닌 재생을 바탕과 블렌드한 뒤 가산 재생을 더한다.
class AnimationSlotEvaluator {
public:
    AnimationSlotEvaluator(const PoseSkeleton& bones, const RequiredBones& required,
                           const AnimationSlotOptions& options,
                           AnimationSlotScratch& scratch) noexcept
        : bones_(bones), required_(required), options_(options), scratch_(scratch) {
    }

    // 가중 합을 구하고 작업 버퍼를 잡는다.
    Result<void> Prepare(Span<const AnimationSlotPlayback> playbacks) noexcept;

    // 본별 블렌드 프로필을 쓰는지다. 참이면 BlendByBone과 AddAdditivesByBone을 부른다.
    bool BlendsByBone() const noexcept {
        return blendsByBone_;
    }

    // 가산이 아닌 재생과 바탕을 블렌드한다.
    Result<void> Blend(Span<const AnimationSlotPlayback> playbacks, Span<const Transform3f> source,
                       const PoseChannels& sourceChannels, Span<Transform3f> out,
                       PoseChannels& outChannels) noexcept;

    // 가산 재생을 순서대로 out에 더한다.
    Result<void> AddAdditives(Span<const AnimationSlotPlayback> playbacks, Span<Transform3f> out,
                              PoseChannels& outChannels) noexcept;

    // Blend와 AddAdditives의 본마다 가중이 다른 형태다(7.3절).
    Result<void> BlendByBone(Span<const AnimationSlotPlayback> playbacks,
                             Span<const Transform3f> source, const PoseChannels& sourceChannels,
                             Span<Transform3f> out, PoseChannels& outChannels) noexcept;
    Result<void> AddAdditivesByBone(Span<const AnimationSlotPlayback> playbacks,
                                    Span<Transform3f> out, PoseChannels& outChannels) noexcept;

private:
    static AdditiveType Additive(const AnimationSlotPlayback& playback) noexcept {
        return playback.composition->tracks[playback.track].additiveType;
    }

    // 작업 버퍼의 at번째 pose다.
    Span<Transform3f> PoseAt(usize at) const noexcept {
        return scratch_.poses.View().Slice(at * bones_.BoneCount(), bones_.BoneCount());
    }

    // 작업 버퍼의 at번째 본별 가중이다.
    Span<float> BoneWeightsAt(usize at) const noexcept {
        return scratch_.boneWeights.View().Slice(at * bones_.BoneCount(), bones_.BoneCount());
    }

    // 재생이 메시에 있는 프로필로 블렌드하는 중인지다.
    bool UsesProfile(const AnimationSlotPlayback& playback) const noexcept {
        for (const AnimationCompositionBlendStep& step : playback.blendSteps) {
            if (bones_.FindBlendProfile(step.boneProfile) != nullptr) {
                return true;
            }
        }

        return false;
    }

    Result<void> PrepareBoneWeights(usize blended) noexcept;
    // 본별 블렌드에서 평가할 재생인지다. 프로필이 있으면 가중이 0이어도 앞서간 본이 있다.
    bool IsRelevantByBone(const AnimationSlotPlayback& playback) const noexcept;
    // 재생 count개의 본별 가중을 합이 1이 되게 나눈다. hasSource면 남은 가중을 count번째에 쓴다.
    void NormalizeBoneWeights(usize count, bool hasSource) noexcept;
    Result<void> CopySource(Span<const Transform3f> source, const PoseChannels& sourceChannels,
                            Span<Transform3f> out, PoseChannels& outChannels) const noexcept;

    // 재생 count개의 속성과 바탕의 속성을 섞는다. weightOf(번호, 본)은 평가하는 본에서의 가중이고
    // count번째가 바탕이다.
    template <typename WeightOf>
    Result<void> BlendAttributes(usize count, const WeightOf& weightOf,
                                 const AnimationAttributeSet& source,
                                 AnimationAttributeSet& out) noexcept;

    // 재생 하나의 pose와 커브와 속성을 작업 버퍼의 at번째에 쓴다.
    Result<void> Evaluate(const AnimationSlotPlayback& playback, usize at) noexcept;
    Result<void> EvaluateClip(const AnimationSlotPlayback& playback,
                              const AnimationCompositionClipPosition& position,
                              Span<Transform3f> local, PoseChannels& channels) noexcept;

    const PoseSkeleton& bones_;
    const RequiredBones& required_;
    AnimationSlotOptions options_;
    AnimationSlotScratch& scratch_;
    AnimationSlotWeights weights_;
    bool blendsByBone_ = false;
};

Result<void> AnimationSlotEvaluator::Prepare(Span<const AnimationSlotPlayback> playbacks) noexcept {
    // 가산 재생은 하나씩 더하므로 버퍼 하나를 돌려 쓴다.
    usize blended = 0;
    float total = 0.0f;
    bool hasProfile = false;
    weights_ = ComputeAnimationSlotWeights(playbacks);
    for (const AnimationSlotPlayback& playback : playbacks) {
        ROCKS_ASSERT(playback.binding != nullptr);
        if (!UsesAnimationSlot(playback)) {
            continue;
        }

        total += playback.weight;
        hasProfile = hasProfile || UsesProfile(playback);
        if (Additive(playback) == AdditiveType::None) {
            ++blended;
        }
    }

    // 모든 재생의 가중이 0이면 프로필이 있어도 바탕을 그대로 쓴다(UE와 같다).
    blendsByBone_ = hasProfile && animation_runtime_detail::IsRelevantWeight(total);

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

    while (scratch_.channels.Size() < poseCount) {
        if (auto added =
                scratch_.channels.TryPushBack(PoseChannels(scratch_.channels.GetAllocator()));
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

    if (auto reserved = scratch_.blendWeights.TryReserve(blended + 1); !reserved) {
        return reserved;
    }

    return blendsByBone_ ? PrepareBoneWeights(blended) : Result<void>::Success();
}

Result<void> AnimationSlotEvaluator::PrepareBoneWeights(usize blended) noexcept {
    const usize count = (blended + 1) * bones_.BoneCount();
    if (scratch_.boneWeights.Size() < count) {
        if (auto sized = scratch_.boneWeights.TryResize(count); !sized) {
            return sized;
        }
    }

    return scratch_.boneWeightRows.TryReserve(blended + 1);
}

Result<void> AnimationSlotEvaluator::CopySource(Span<const Transform3f> source,
                                                const PoseChannels& sourceChannels,
                                                Span<Transform3f> out,
                                                PoseChannels& outChannels) const noexcept {
    for (const uint16 bone : required_.Evaluate()) {
        out[bone] = source[bone];
    }

    return outChannels.TryAssign(sourceChannels);
}

template <typename WeightOf>
Result<void> AnimationSlotEvaluator::BlendAttributes(usize count, const WeightOf& weightOf,
                                                     const AnimationAttributeSet& source,
                                                     AnimationAttributeSet& out) noexcept {
    AnimationAttributeBlender& blender = scratch_.attributeBlender;
    blender.Begin();
    for (usize at = 0; at < count; ++at) {
        if (auto added = blender.TryAdd(
                scratch_.channels[at].attributes,
                [&weightOf, at](uint16 bone) noexcept { return weightOf(at, bone); });
            !added) {
            return added;
        }
    }

    // 평가하지 않는 본은 바탕의 속성만 있다. 그 본의 가중은 읽지 않는다.
    if (auto added = blender.TryAdd(source,
                                    [&](uint16 bone) noexcept {
                                        return required_.Contains(bone) ? weightOf(count, bone)
                                                                        : 1.0f;
                                    });
        !added) {
        return added;
    }

    const auto totalOf = [&](uint16 bone) noexcept {
        if (!required_.Contains(bone)) {
            return 1.0;
        }

        double total = 0.0;
        for (usize at = 0; at <= count; ++at) {
            total += AnimationAttributeBlender::CountedWeight(weightOf(at, bone));
        }

        return total;
    };
    return blender.TryFinish(totalOf, out);
}

Result<void> AnimationSlotEvaluator::Blend(Span<const AnimationSlotPlayback> playbacks,
                                           Span<const Transform3f> source,
                                           const PoseChannels& sourceChannels,
                                           Span<Transform3f> out,
                                           PoseChannels& outChannels) noexcept {
    scratch_.blendPoses.Clear();
    scratch_.blendCurves.Clear();
    scratch_.blendWeights.Clear();
    for (const AnimationSlotPlayback& playback : playbacks) {
        const float weight = weights_.Of(playback);
        if (Additive(playback) != AdditiveType::None ||
            !animation_runtime_detail::IsRelevantWeight(weight)) {
            continue;
        }

        const usize at = scratch_.blendPoses.Size();
        if (auto evaluated = Evaluate(playback, at); !evaluated) {
            return evaluated;
        }

        // Prepare가 용량을 잡았다.
        (void)scratch_.blendPoses.TryPushBack(PoseAt(at));
        (void)scratch_.blendCurves.TryPushBack(&scratch_.channels[at].curves);
        (void)scratch_.blendWeights.TryPushBack(weight);
    }

    const usize count = scratch_.blendPoses.Size();
    if (count == 0) {
        return CopySource(source, sourceChannels, out, outChannels);
    }

    // 바탕은 UE처럼 마지막에 더한다. 회전의 반구가 첫 pose를 따르기 때문이다.
    if (animation_runtime_detail::IsRelevantWeight(weights_.source)) {
        (void)scratch_.blendPoses.TryPushBack(source);
        (void)scratch_.blendCurves.TryPushBack(&sourceChannels.curves);
        (void)scratch_.blendWeights.TryPushBack(weights_.source);
    }

    BlendPoses(scratch_.blendPoses.View(), scratch_.blendWeights.View(), required_.Evaluate(), out);
    if (auto blended = BlendCurves(scratch_.blendCurves.View(), scratch_.blendWeights.View(),
                                   outChannels.curves);
        !blended) {
        return blended;
    }

    return BlendAttributes(
        count,
        [this, count](usize at, uint16) noexcept {
            return at == count ? weights_.source : scratch_.blendWeights[at];
        },
        sourceChannels.attributes, outChannels.attributes);
}

Result<void> AnimationSlotEvaluator::AddAdditives(Span<const AnimationSlotPlayback> playbacks,
                                                  Span<Transform3f> out,
                                                  PoseChannels& outChannels) noexcept {
    for (const AnimationSlotPlayback& playback : playbacks) {
        const AdditiveType type = Additive(playback);
        const float weight = weights_.Of(playback);
        if (type == AdditiveType::None || !animation_runtime_detail::IsRelevantWeight(weight)) {
            continue;
        }

        if (auto evaluated = Evaluate(playback, 0); !evaluated) {
            return evaluated;
        }

        AccumulateAdditive(bones_, out, PoseAt(0), weight, type, required_.Evaluate());
        const PoseChannels& channels = scratch_.channels[0];
        if (auto added = AccumulateCurves(outChannels.curves, channels.curves, weight); !added) {
            return added;
        }

        if (auto added = AccumulateAdditiveAnimationAttributes(outChannels.attributes,
                                                               channels.attributes, weight);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool AnimationSlotEvaluator::IsRelevantByBone(
    const AnimationSlotPlayback& playback) const noexcept {
    return UsesAnimationSlot(playback) &&
           (UsesProfile(playback) || animation_runtime_detail::IsRelevantWeight(playback.weight));
}

void AnimationSlotEvaluator::NormalizeBoneWeights(usize count, bool hasSource) noexcept {
    // 바탕이 있으면 합이 1을 넘을 때만 나눈다. 없으면 늘 나눈다. 이때 합은 0이 아니다. 바탕이
    // 없으려면 가중이 있는 재생이 있어야 하고, 그 재생의 본별 가중은 1e-5 이상이다.
    const float threshold =
        hasSource ? 1.0f + animation_runtime_detail::ZeroAnimWeightThreshold : 0.0f;
    for (const uint16 bone : required_.Evaluate()) {
        float total = 0.0f;
        for (usize index = 0; index < count; ++index) {
            total += BoneWeightsAt(index)[bone];
        }

        const float divisor = total > threshold ? total : 1.0f;
        float covered = 0.0f;
        for (usize index = 0; index < count; ++index) {
            float& weight = BoneWeightsAt(index)[bone];
            weight /= divisor;
            covered += weight;
        }

        if (hasSource) {
            BoneWeightsAt(count)[bone] = 1.0f - covered;
        }
    }
}

Result<void> AnimationSlotEvaluator::BlendByBone(Span<const AnimationSlotPlayback> playbacks,
                                                 Span<const Transform3f> source,
                                                 const PoseChannels& sourceChannels,
                                                 Span<Transform3f> out,
                                                 PoseChannels& outChannels) noexcept {
    scratch_.blendPoses.Clear();
    scratch_.blendCurves.Clear();
    scratch_.blendWeights.Clear();
    scratch_.boneWeightRows.Clear();
    // 커브의 가중이다. 커브에는 본이 없으므로 프로필을 쓰지 않는다.
    float curveTotal = 0.0f;
    for (const AnimationSlotPlayback& playback : playbacks) {
        if (Additive(playback) != AdditiveType::None || !IsRelevantByBone(playback)) {
            continue;
        }

        const usize at = scratch_.blendPoses.Size();
        if (auto evaluated = Evaluate(playback, at); !evaluated) {
            return evaluated;
        }

        EvaluateBoneBlendWeights(bones_, playback.blendSteps, playback.weight, required_.Evaluate(),
                                 BoneWeightsAt(at));
        curveTotal += playback.weight;
        // Prepare가 용량을 잡았다.
        (void)scratch_.blendPoses.TryPushBack(PoseAt(at));
        (void)scratch_.blendCurves.TryPushBack(&scratch_.channels[at].curves);
        (void)scratch_.blendWeights.TryPushBack(playback.weight);
        (void)scratch_.boneWeightRows.TryPushBack(BoneWeightsAt(at));
    }

    const usize count = scratch_.blendPoses.Size();
    if (count == 0) {
        return CopySource(source, sourceChannels, out, outChannels);
    }

    const bool hasSource = animation_runtime_detail::IsRelevantWeight(weights_.source);
    NormalizeBoneWeights(count, hasSource);
    if (hasSource) {
        (void)scratch_.blendPoses.TryPushBack(source);
        (void)scratch_.blendCurves.TryPushBack(&sourceChannels.curves);
        // UE는 7.1절의 바탕 가중을 쓴다. 가산 재생이 함께 있으면 커브의 가중 합이 1을 넘으므로
        // 따르지 않는다(9장).
        (void)scratch_.blendWeights.TryPushBack(math::Max(1.0f - curveTotal, 0.0f));
        (void)scratch_.boneWeightRows.TryPushBack(BoneWeightsAt(count));
    }

    const float curveDivisor = math::Max(curveTotal, 1.0f);
    for (float& weight : scratch_.blendWeights) {
        weight /= curveDivisor;
    }

    BlendPosesByBone(scratch_.blendPoses.View(), scratch_.boneWeightRows.View(),
                     required_.Evaluate(), out);
    if (auto blended = BlendCurves(scratch_.blendCurves.View(), scratch_.blendWeights.View(),
                                   outChannels.curves);
        !blended) {
        return blended;
    }

    return BlendAttributes(
        count,
        [this, count, hasSource](usize at, uint16 bone) noexcept {
            return at < count || hasSource ? BoneWeightsAt(at)[bone] : 0.0f;
        },
        sourceChannels.attributes, outChannels.attributes);
}

Result<void> AnimationSlotEvaluator::AddAdditivesByBone(Span<const AnimationSlotPlayback> playbacks,
                                                        Span<Transform3f> out,
                                                        PoseChannels& outChannels) noexcept {
    for (const AnimationSlotPlayback& playback : playbacks) {
        const AdditiveType type = Additive(playback);
        if (type == AdditiveType::None || !IsRelevantByBone(playback)) {
            continue;
        }

        if (auto evaluated = Evaluate(playback, 0); !evaluated) {
            return evaluated;
        }

        EvaluateBoneBlendWeights(bones_, playback.blendSteps, playback.weight, required_.Evaluate(),
                                 BoneWeightsAt(0));
        AccumulateAdditiveByBone(bones_, out, PoseAt(0), BoneWeightsAt(0), type,
                                 required_.Evaluate());
        const PoseChannels& channels = scratch_.channels[0];
        if (auto added = AccumulateCurves(outChannels.curves, channels.curves, playback.weight);
            !added) {
            return added;
        }

        if (auto added = AccumulateAdditiveAnimationAttributesByBone(
                outChannels.attributes, channels.attributes, BoneWeightsAt(0));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationSlotEvaluator::Evaluate(const AnimationSlotPlayback& playback,
                                              usize at) noexcept {
    const AnimationCompositionData& composition = *playback.composition;
    PoseChannels& channels = scratch_.channels[at];
    channels.Clear();
    const Optional<AnimationCompositionClipPosition> position = FindAnimationCompositionClip(
        composition.tracks[playback.track], playback.position, playback.atSectionEnd);
    // 세그먼트가 없는 트랙은 앞에서 건너뛰었다.
    ROCKS_ASSERT(position);
    if (auto evaluated = EvaluateClip(playback, *position, PoseAt(at), channels); !evaluated) {
        return evaluated;
    }

    // 같은 이름이면 컴포지션의 커브가 클립의 커브를 덮는다(UE Combine).
    for (const ClipCurve& curve : composition.curves) {
        if (auto set = channels.curves.TrySet(curve.name, curve.curve.Evaluate(playback.position));
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationSlotEvaluator::EvaluateClip(const AnimationSlotPlayback& playback,
                                                  const AnimationCompositionClipPosition& position,
                                                  Span<Transform3f> local,
                                                  PoseChannels& channels) noexcept {
    const AnimationCompositionData& composition = *playback.composition;
    const uint32 index = composition.tracks[playback.track].segments[position.segment].clip;
    const Span<const SharedAnimationClip> clips = composition.clips.View();
    const Span<const ClipBinding> bindings = playback.binding->clips.View();
    // 쓰는 범위의 끝은 클립 길이를 허용 오차만큼 넘을 수 있다. 커브는 넘은 시간을 외삽하므로
    // 자른다.
    const double seconds =
        math::Min(position.seconds, static_cast<double>(clips[index].data->playLength));
    EvaluateSharedAnimationClip(bones_, required_, clips, bindings, index, seconds,
                                options_.extractRootMotion, local, scratch_.component.View(),
                                scratch_.baseLocal.View());
    if (auto evaluated = EvaluateSharedAnimationClipCurves(
            clips, bindings, index, seconds, channels.curves, scratch_.baseChannels.curves);
        !evaluated) {
        return evaluated;
    }

    return EvaluateSharedAnimationClipAttributes(required_, clips, bindings, index, seconds,
                                                 options_.attributeModes, channels.attributes,
                                                 scratch_.baseChannels.attributes);
}

} // namespace animation_composition_detail

Result<void> EvaluateAnimationSlot(const PoseSkeleton& bones, const RequiredBones& required,
                                   Span<const AnimationSlotPlayback> playbacks,
                                   const AnimationSlotOptions& options,
                                   Span<const Transform3f> source,
                                   const PoseChannels& sourceChannels, Span<Transform3f> out,
                                   PoseChannels& outChannels,
                                   AnimationSlotScratch& scratch) noexcept {
    ROCKS_ASSERT(source.Size() == bones.BoneCount() && out.Size() == bones.BoneCount());
    ROCKS_ASSERT(source.Data() != out.Data() && &sourceChannels != &outChannels);
    animation_composition_detail::AnimationSlotEvaluator evaluator(bones, required, options,
                                                                   scratch);
    if (auto prepared = evaluator.Prepare(playbacks); !prepared) {
        return prepared;
    }

    if (evaluator.BlendsByBone()) {
        if (auto blended =
                evaluator.BlendByBone(playbacks, source, sourceChannels, out, outChannels);
            !blended) {
            return blended;
        }

        return evaluator.AddAdditivesByBone(playbacks, out, outChannels);
    }

    if (auto blended = evaluator.Blend(playbacks, source, sourceChannels, out, outChannels);
        !blended) {
        return blended;
    }

    return evaluator.AddAdditives(playbacks, out, outChannels);
}

} // namespace rocks
