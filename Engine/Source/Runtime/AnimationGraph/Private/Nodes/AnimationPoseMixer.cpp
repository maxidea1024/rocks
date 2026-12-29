#include "AnimationPoseMixer.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>

namespace rocks::animation_nodes {

Result<void> PoseMixer::Reserve(uint32 count) noexcept {
    if (auto reserved = poses_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = channels_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = curves_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = weights_.TryReserve(count); !reserved) {
        return reserved;
    }

    return boneWeights_.TryReserve(count);
}

Result<void> PoseMixer::Mix(AnimationEvaluateContext& context, Span<const float> weights,
                            Span<const float> boneWeights) noexcept {
    const usize boneCount = context.Bones().BoneCount();
    ROCKS_ASSERT(boneWeights.IsEmpty() || boneWeights.Size() == weights.Size() * boneCount);
    poses_.Clear();
    channels_.Clear();
    curves_.Clear();
    weights_.Clear();
    boneWeights_.Clear();
    uint32 last = 0;
    for (uint32 index = 0; index < weights.Size(); ++index) {
        if (!context.IsInputEvaluated(index)) {
            continue;
        }

        const AnimationPoseBuffer& input = context.Input(index);
        if (auto added = poses_.TryPushBack(input.Local()); !added) {
            return added;
        }

        if (auto added = channels_.TryPushBack(&input.Channels()); !added) {
            return added;
        }

        if (auto added = curves_.TryPushBack(&input.Channels().curves); !added) {
            return added;
        }

        if (auto added = weights_.TryPushBack(weights[index]); !added) {
            return added;
        }

        if (!boneWeights.IsEmpty()) {
            if (auto added = boneWeights_.TryPushBack(
                    boneWeights.Slice(static_cast<usize>(index) * boneCount, boneCount));
                !added) {
                return added;
            }
        }

        last = index;
    }

    if (poses_.Size() == 1 && weights_[0] >= 1.0f - ZeroAnimationBlendWeight) {
        auto output = context.TakeInput(last);
        return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
    }

    auto output = context.NewOutput();
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    const Span<const uint16> bones = context.Required().Evaluate();
    const Span<Transform3f> local = output.Value()->Local();
    if (poses_.IsEmpty()) {
        if (context.Space() == AnimationPoseSpace::Pose) {
            ResetToReferencePose(context.Bones(), bones, local);
        } else {
            ResetToAdditiveIdentity(bones, local);
        }

        return Result<void>::Success();
    }

    if (!boneWeights_.IsEmpty()) {
        BlendPosesByBone(poses_.View(), boneWeights_.View(), bones, local);
    } else {
        BlendPoses(poses_.View(), weights_.View(), bones, local);
        if (poses_.Size() == 1) {
            // 자세 하나는 가중만 곱해져 나온다. 이 자세를 다시 섞는 쪽의 비율이 틀어지지 않게
            // 한다.
            NormalizePoseRotations(bones, local);
        }
    }

    PoseChannels& channels = output.Value()->Channels();
    if (auto blended = BlendCurves(curves_.View(), weights_.View(), channels.curves); !blended) {
        return blended;
    }

    return BlendAttributes(context, channels.attributes);
}

Result<void> PoseMixer::BlendAttributes(AnimationEvaluateContext& context,
                                        AnimationAttributeSet& out) const noexcept {
    const auto weightOf = [this](usize input, uint16 bone) noexcept {
        return boneWeights_.IsEmpty() ? weights_[input] : boneWeights_[input][bone];
    };
    AnimationAttributeBlender& blender = context.AttributeBlender();
    blender.Begin();
    for (usize input = 0; input < channels_.Size(); ++input) {
        if (auto added = blender.TryAdd(
                channels_[input]->attributes,
                [&weightOf, input](uint16 bone) noexcept { return weightOf(input, bone); });
            !added) {
            return added;
        }
    }

    const auto totalOf = [&](uint16 bone) noexcept {
        double total = 0.0;
        for (usize input = 0; input < channels_.Size(); ++input) {
            total += AnimationAttributeBlender::CountedWeight(weightOf(input, bone));
        }

        return total;
    };
    return blender.TryFinish(totalOf, out);
}

} // namespace rocks::animation_nodes
