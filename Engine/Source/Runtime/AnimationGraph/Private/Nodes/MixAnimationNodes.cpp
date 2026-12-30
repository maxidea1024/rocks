#include "AnimationIndexedPins.h"
#include "AnimationPoseMixer.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationNodeWeight.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>

// 둘 섞기와 여럿 섞기 노드다(Docs/Design/AnimationGraph 14.8절).
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin TwoWayBlendPins[] = {
    AnimationInputPin("A", AnimationPinType::Pose),
    AnimationInputPin("B", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

struct TwoWayBlendSettings {
    WeightSettings weight;
    bool resetOnActivate = false;
    bool alwaysUpdate = false;
};

Result<void> ReadTwoWayBlend(AnimationSettingsReader& reader, TwoWayBlendSettings& out) noexcept {
    if (auto read = ReadWeight(reader, out.weight); !read) {
        return read;
    }

    AnimationPropertyFields fields(reader.Properties());
    fields.Bool("resetOnActivate", out.resetOnActivate);
    fields.Bool("alwaysUpdate", out.alwaysUpdate);
    return fields.Finish();
}

Result<void> DescribeTwoWayBlend(nodegraph::NodePropertyReader& properties,
                                 AnimationNodePinList& pins) noexcept {
    return DescribeWeightPin(properties, 0.0f, pins);
}

// 가중 0이면 A, 1이면 B다(UE FAnimNode_TwoWayBlend).
class TwoWayBlendNode {
public:
    using Settings = TwoWayBlendSettings;

    explicit TwoWayBlendNode(Allocator&) noexcept {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings) noexcept {
        return CheckEasing(binding, settings.weight.easing);
    }

    void Reset() noexcept {
        weight_.Reset();
        weightOfB_ = 0.0f;
        wasRelevant_[0] = false;
        wasRelevant_[1] = false;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        weightOfB_ = weight_.Update(context, settings.weight);
        const bool relevantA = weightOfB_ < 1.0f - ZeroAnimationBlendWeight;
        const bool relevantB = weightOfB_ > ZeroAnimationBlendWeight;
        // 하나만 의미가 있으면 남은 가중까지 모두 준다.
        UpdateInput(context, settings, 0, relevantA, relevantB ? 1.0f - weightOfB_ : 1.0f);
        UpdateInput(context, settings, 1, relevantB, relevantA ? weightOfB_ : 1.0f);
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        const bool blends = context.IsInputEvaluated(0) && context.IsInputEvaluated(1);
        auto output = context.TakeInput(context.IsInputEvaluated(0) ? 0 : 1);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        if (!blends) {
            return Result<void>::Success();
        }

        const AnimationPoseBuffer& other = context.Input(1);
        AnimationPoseBuffer& result = *output.Value();
        BlendTwoPoses(result.Local(), other.Local(), 1.0f - weightOfB_,
                      context.Required().Evaluate(), result.Local());
        PoseChannels& channels = result.Channels();
        if (auto blended = LerpCurvesTo(channels.curves, other.Channels().curves, weightOfB_);
            !blended) {
            return blended;
        }

        return BlendAnimationAttributes(channels.attributes, other.Channels().attributes,
                                        weightOfB_);
    }

private:
    void UpdateInput(AnimationUpdateContext& context, const Settings& settings, uint32 index,
                     bool relevant, float weight) noexcept {
        if (relevant) {
            if (settings.resetOnActivate && !wasRelevant_[index]) {
                context.ResetPose(index);
            }

            context.UpdatePose(index, weight);
        } else if (settings.alwaysUpdate) {
            AnimationPoseUpdate options;
            options.rootMotion = 0.0f;
            options.evaluate = false;
            context.UpdatePose(index, AlwaysUpdateWeight, options);
        }

        wasRelevant_[index] = relevant;
    }

    NodeWeight weight_;
    float weightOfB_ = 0.0f;
    bool wasRelevant_[2] = {};
};

constexpr IndexedPinNames PoseKeys("Pose");
constexpr IndexedPinNames PoseNames("Pose ");
constexpr IndexedPinNames WeightKeys("Weight");
constexpr IndexedPinNames WeightNames("Weight ");

constexpr AnimationNodePin MultiBlendPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

struct MultiBlendSettings {
    uint32 inputCount = AnimationMultiBlendProperties().inputCount;
    bool normalize = AnimationMultiBlendProperties().normalize;
    float scale = AnimationMultiBlendProperties().scale;
    float bias = AnimationMultiBlendProperties().bias;
};

Result<void> ReadMultiBlend(AnimationSettingsReader& reader, MultiBlendSettings& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Count("inputCount", 1, MaxIndexedPins, out.inputCount);
    fields.Bool("normalize", out.normalize);
    fields.Float("scale", out.scale);
    fields.Float("bias", out.bias);
    return fields.Finish();
}

Result<void> DescribeMultiBlend(nodegraph::NodePropertyReader& properties,
                                AnimationNodePinList& pins) noexcept {
    uint32 count = AnimationMultiBlendProperties().inputCount;
    AnimationPropertyFields fields(properties);
    fields.Count("inputCount", 1, MaxIndexedPins, count);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    for (uint32 index = 0; index < count; ++index) {
        AnimationNodePin pose = AnimationInputPin(PoseKeys[index], AnimationPinType::Pose);
        pose.displayName = PoseNames[index];
        if (auto added = pins.Add(pose); !added) {
            return added;
        }

        AnimationNodePin weight = AnimationInputPin(WeightKeys[index], AnimationPinType::Float);
        weight.displayName = WeightNames[index];
        if (auto added = pins.Add(weight); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 입력마다의 가중으로 섞는다(UE FAnimNode_MultiWayBlend).
class MultiBlendNode {
public:
    using Settings = MultiBlendSettings;

    explicit MultiBlendNode(Allocator& allocator) noexcept
        : weights_(allocator), mixer_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding&, const Settings& settings) noexcept {
        if (auto sized = weights_.TryResize(settings.inputCount); !sized) {
            return sized;
        }

        return mixer_.Reserve(settings.inputCount);
    }

    void Reset() noexcept {
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        const float sum = UpdateWeights(context, settings);
        for (uint32 index = 0; index < weights_.Size(); ++index) {
            const float weight = weights_[index];
            if (weight > ZeroAnimationBlendWeight) {
                // 합이 1을 넘어도 이동이 부풀지 않는다.
                AnimationPoseUpdate options;
                options.rootMotion = weight / math::Max(sum, 1.0f);
                context.UpdatePose(index, weight, options);
            }
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return mixer_.Mix(context, weights_.View());
    }

private:
    // 가중을 구하고 그 합을 돌려준다.
    float UpdateWeights(const AnimationUpdateContext& context, const Settings& settings) noexcept {
        // 유한한 float끼리의 계산이라 double에서는 넘치지 않는다.
        double total = 0.0;
        for (uint32 index = 0; index < weights_.Size(); ++index) {
            total += context.Value(index).AsFloat();
        }

        const double scale = settings.scale;
        const double bias = settings.bias;
        const bool isEmpty = total * scale + bias <= ZeroAnimationBlendWeight ||
                             (settings.normalize && total == 0.0);
        float sum = 0.0f;
        for (uint32 index = 0; index < weights_.Size(); ++index) {
            double weight = context.Value(index).AsFloat();
            if (isEmpty) {
                weight = 0.0;
            } else {
                weight = (settings.normalize ? weight / total : weight) * scale + bias;
            }

            weights_[index] = static_cast<float>(math::Clamp(weight, 0.0, 1.0));
            sum += weights_[index];
        }

        return sum;
    }

    Array<float> weights_;
    PoseMixer mixer_;
};

constexpr AnimationNodeType MixTable[] = {
    WithReferences(WithDescribedPins(
                       WithSettings<TwoWayBlendSettings, &ReadTwoWayBlend>(
                           PoseNode<TwoWayBlendNode>(AnimationTwoWayBlendNodeKey, "Blend Two Poses",
                                                     PoseBlendCategory, TwoWayBlendPins,
                                                     AnimationPoseRule::SameAsInputs,
                                                     "Weight 0 gives A, 1 gives B."),
                           &GeneratedType<AnimationTwoWayBlendProperties>::Schema),
                       &DescribeTwoWayBlend),
                   &CollectWeightReference),
    WithDescribedPins(WithSettings<MultiBlendSettings, &ReadMultiBlend>(
                          PoseNode<MultiBlendNode>(AnimationMultiBlendNodeKey,
                                                   "Blend Multiple Poses", PoseBlendCategory,
                                                   MultiBlendPins, AnimationPoseRule::SameAsInputs,
                                                   "Blends any number of poses by their weights."),
                          &GeneratedType<AnimationMultiBlendProperties>::Schema),
                      &DescribeMultiBlend),
};

} // namespace

Span<const AnimationNodeType> MixNodes() noexcept {
    return MixTable;
}

} // namespace rocks::animation_nodes
