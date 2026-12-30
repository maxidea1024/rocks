#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.h>
#include <AnimationGraph/Nodes/AnimationNodeLod.h>
#include <AnimationGraph/Nodes/AnimationNodeWeight.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Meta/GeneratedType.h>

// 가산 더하기와 만들기 노드다(Docs/Design/AnimationGraph 14.8절).
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin ApplyAdditivePins[] = {
    AnimationInputPin("Base", AnimationPinType::Pose),
    AnimationInputPin("Additive", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin MakeAdditivePins[] = {
    AnimationInputPin("Base", AnimationPinType::Pose),
    AnimationInputPin("Pose", AnimationPinType::Pose),
    AnimationOutputPin("Additive", AnimationPinType::Pose),
};

struct ApplyAdditiveSettings {
    WeightSettings weight;
    int32 maxLod = EveryLod;
};

Result<void> ReadApplyAdditive(AnimationSettingsReader& reader,
                               ApplyAdditiveSettings& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    ReadMaxLod(fields, out.maxLod);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    return ReadWeight(reader, out.weight);
}

Result<void> DescribeApplyAdditive(nodegraph::NodePropertyReader& properties,
                                   AnimationNodePinList& pins) noexcept {
    return DescribeWeightPin(properties, 1.0f, pins);
}

// 바탕에 차이값을 더한다. 더하는 공간은 입력이 정한다(UE FAnimNode_ApplyAdditive,
// FAnimNode_ApplyMeshSpaceAdditive).
class ApplyAdditiveNode {
public:
    using Settings = ApplyAdditiveSettings;

    explicit ApplyAdditiveNode(Allocator&) noexcept {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings) noexcept {
        return CheckEasing(binding, settings.weight.easing);
    }

    void Reset() noexcept {
        weight_.Reset();
        additiveWeight_ = 0.0f;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        context.UpdatePose(0, 1.0f);
        if (IsPastMaxLod(context, settings.maxLod)) {
            return Result<void>::Success();
        }

        additiveWeight_ = weight_.Update(context, settings.weight);
        if (additiveWeight_ > ZeroAnimationBlendWeight) {
            AnimationPoseUpdate options;
            options.rootMotion = 0.0f;
            context.UpdatePose(1, additiveWeight_, options);
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        auto output = context.TakeInput(0);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        if (!context.IsInputEvaluated(1)) {
            return Result<void>::Success();
        }

        const AnimationPoseBuffer& additive = context.Input(1);
        // 움직임 없음은 두 공간의 결과가 같다.
        const AdditiveType type = context.InputSpace(1) == AnimationPoseSpace::MeshAdditive
                                      ? AdditiveType::MeshSpaceRotation
                                      : AdditiveType::LocalSpace;
        AccumulateAdditive(context.Bones(), output.Value()->Local(), additive.Local(),
                           additiveWeight_, type, context.Required().Evaluate());
        PoseChannels& channels = output.Value()->Channels();
        if (auto added =
                AccumulateCurves(channels.curves, additive.Channels().curves, additiveWeight_);
            !added) {
            return added;
        }

        return AccumulateAdditiveAnimationAttributes(
            channels.attributes, additive.Channels().attributes, additiveWeight_);
    }

private:
    NodeWeight weight_;
    float additiveWeight_ = 0.0f;
};

// Pose에서 Base를 뺀 차이값이다(UE FAnimNode_MakeDynamicAdditive).
template <bool MeshSpace>
class MakeAdditiveNode {
public:
    Result<void> Update(AnimationUpdateContext& context) noexcept {
        AnimationPoseUpdate options;
        options.rootMotion = 0.0f;
        context.UpdatePose(0, 1.0f, options);
        context.UpdatePose(1, 1.0f, options);
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context) noexcept {
        auto output = context.TakeInput(1);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        const Span<const uint16> bones = context.Required().Evaluate();
        const Span<Transform3f> pose = output.Value()->Local();
        const AnimationPoseBuffer& base = context.Input(0);
        if constexpr (MeshSpace) {
            auto work = context.WorkPose();
            if (!work) {
                return Result<void>::Failure(work.Error());
            }

            const Span<Transform3f> meshBase = work.Value();
            for (const uint16 bone : bones) {
                meshBase[bone] = base.Local()[bone];
            }

            ConvertToMeshRotation(context.Bones(), pose, bones);
            ConvertToMeshRotation(context.Bones(), meshBase, bones);
            ConvertToAdditive(pose, meshBase, bones);
        } else {
            ConvertToAdditive(pose, base.Local(), bones);
        }

        PoseChannels& channels = output.Value()->Channels();
        if (auto converted = ConvertCurvesToAdditive(channels.curves, base.Channels().curves);
            !converted) {
            return converted;
        }

        return ConvertAnimationAttributesToAdditive(channels.attributes,
                                                    base.Channels().attributes);
    }
};

constexpr AnimationNodeType AdditiveTable[] = {
    WithReferences(
        WithDescribedPins(WithSettings<ApplyAdditiveSettings, &ReadApplyAdditive>(
                              PoseNode<ApplyAdditiveNode>(
                                  AnimationApplyAdditiveNodeKey, "Apply Additive",
                                  PoseAdditiveCategory, ApplyAdditivePins,
                                  AnimationPoseRule::ApplyAdditive, "Adds a difference to a pose."),
                              &GeneratedType<AnimationApplyAdditiveProperties>::Schema),
                          &DescribeApplyAdditive),
        &CollectWeightReference),
    PoseNode<MakeAdditiveNode<false>>(
        AnimationMakeAdditiveNodeKey, "Make Additive", PoseAdditiveCategory, MakeAdditivePins,
        AnimationPoseRule::MakeLocalAdditive, "The difference between a pose and its base."),
    PoseNode<MakeAdditiveNode<true>>(
        AnimationMakeMeshAdditiveNodeKey, "Make Mesh Space Additive", PoseAdditiveCategory,
        MakeAdditivePins, AnimationPoseRule::MakeMeshAdditive,
        "The difference between a pose and its base. Rotations are compared in mesh space."),
};

} // namespace

Span<const AnimationNodeType> AdditiveNodes() noexcept {
    return AdditiveTable;
}

} // namespace rocks::animation_nodes
