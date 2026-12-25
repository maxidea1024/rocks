#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationGraphValue.generated.h>
#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationParameterProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationParameterProperties.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>

// 파라미터, 상수, 자세 노드다(Docs/Design/AnimationGraph 13.4·13.5절). 자세 노드의 실행은 AG2에서
// 더한다.
namespace rocks::animation_nodes {

namespace {

using GraphPin = AnimationPinType;

template <GraphPin Type>
constexpr AnimationNodePin SourcePins[] = {
    AnimationOutputPin("Value", Type),
};

constexpr AnimationNodePin PoseSourcePins[] = {
    AnimationOutputPin("Pose", GraphPin::Pose),
};

constexpr AnimationNodePin SavePosePins[] = {
    AnimationInputPin("Pose", GraphPin::Pose),
};

constexpr AnimationNodePin OutputPins[] = {
    AnimationInputPin("Result", GraphPin::Pose),
};

constexpr AnimationNodePin ClipPins[] = {
    AnimationInputPin("Rate", GraphPin::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationInputPin("Start", GraphPin::Float),
    AnimationOutputPin("Pose", GraphPin::Pose),
};

constexpr AnimationNodePin BlendPins[] = {
    AnimationInputPin("X", GraphPin::Float),
    AnimationInputPin("Y", GraphPin::Float),
    AnimationInputPin("Rate", GraphPin::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationInputPin("Start", GraphPin::Float),
    AnimationOutputPin("Pose", GraphPin::Pose),
};

constexpr AnimationNodePin TwoWayBlendPins[] = {
    AnimationInputPin("A", GraphPin::Pose),
    AnimationInputPin("B", GraphPin::Pose),
    AnimationInputPin("Weight", GraphPin::Float),
    AnimationOutputPin("Pose", GraphPin::Pose),
};

constexpr AnimationNodePin ApplyAdditivePins[] = {
    AnimationInputPin("Base", GraphPin::Pose),
    AnimationInputPin("Additive", GraphPin::Pose),
    AnimationInputPin("Weight", GraphPin::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationOutputPin("Pose", GraphPin::Pose),
};

Result<void> CollectClip(nodegraph::NodePropertyReader& properties,
                         AnimationReferenceSink& references) noexcept {
    auto clip = properties.ReadGuid("clip", Guid{});
    return clip ? references.Add(AnimationReferenceKind::Clip, clip.Value())
                : Result<void>::Failure(clip.Error());
}

Result<void> CollectBlend(nodegraph::NodePropertyReader& properties,
                          AnimationReferenceSink& references) noexcept {
    auto blend = properties.ReadGuid("blend", Guid{});
    return blend ? references.Add(AnimationReferenceKind::Blend, blend.Value())
                 : Result<void>::Failure(blend.Error());
}

constexpr AnimationNodeType GraphNode(AnimationNodeKind kind, StringView key,
                                      StringView displayName, StringView category,
                                      Span<const AnimationNodePin> pins,
                                      AnimationPropertiesSchemaFn properties = nullptr,
                                      StringView tooltip = {}) noexcept {
    AnimationNodeType type;
    type.key = key;
    type.kind = kind;
    type.pins = pins;
    type.properties = properties;
    type.displayName = displayName;
    type.category = category;
    type.tooltip = tooltip;
    return type;
}

constexpr AnimationNodeType WithAsset(AnimationNodeType type,
                                      AnimationCollectReferencesFn collect) noexcept {
    type.poseRule = AnimationPoseRule::Asset;
    type.collectReferences = collect;
    return type;
}

constexpr AnimationNodeType WithRule(AnimationNodeType type, AnimationPoseRule rule) noexcept {
    type.poseRule = rule;
    return type;
}

template <GraphPin Type>
constexpr AnimationNodeType ParameterNode(StringView key, StringView displayName) noexcept {
    return GraphNode(AnimationNodeKind::Parameter, key, displayName, "Parameters", SourcePins<Type>,
                     &GeneratedType<AnimationParameterProperties>::Schema,
                     "Reads a parameter that the game sets.");
}

template <GraphPin Type>
constexpr AnimationNodeType ConstantNode(StringView key, StringView displayName) noexcept {
    return GraphNode(AnimationNodeKind::Constant, key, displayName, "Constants", SourcePins<Type>,
                     &GeneratedType<AnimationGraphValue>::Schema);
}

constexpr StringView PoseCategory = "Poses";
constexpr StringView PoseBlendCategory = "Poses|Blend";

constexpr AnimationNodeType GraphTable[] = {
    GraphNode(AnimationNodeKind::Output, AnimationOutputNodeKey, "Output Pose", PoseCategory,
              OutputPins, nullptr, "The final pose of the graph."),
    ParameterNode<GraphPin::Bool>("Animation.Parameter.Bool", "Parameter (Boolean)"),
    ParameterNode<GraphPin::Int>("Animation.Parameter.Int", "Parameter (Integer)"),
    ParameterNode<GraphPin::Float>("Animation.Parameter.Float", "Parameter (Float)"),
    ParameterNode<GraphPin::Vec2>("Animation.Parameter.Vec2", "Parameter (Vector2)"),
    ParameterNode<GraphPin::Vec3>("Animation.Parameter.Vec3", "Parameter (Vector3)"),
    ParameterNode<GraphPin::Name>("Animation.Parameter.Name", "Parameter (Name)"),
    ConstantNode<GraphPin::Bool>("Animation.Constant.Bool", "Boolean"),
    ConstantNode<GraphPin::Int>("Animation.Constant.Int", "Integer"),
    ConstantNode<GraphPin::Float>("Animation.Constant.Float", "Float"),
    ConstantNode<GraphPin::Vec2>("Animation.Constant.Vec2", "Vector2"),
    ConstantNode<GraphPin::Vec3>("Animation.Constant.Vec3", "Vector3"),
    ConstantNode<GraphPin::Name>("Animation.Constant.Name", "Name"),
    GraphNode(AnimationNodeKind::Pose, AnimationReferencePoseNodeKey, "Reference Pose",
              PoseCategory, PoseSourcePins),
    WithRule(GraphNode(AnimationNodeKind::Pose, AnimationAdditiveIdentityNodeKey,
                       "Additive Identity", PoseCategory, PoseSourcePins, nullptr,
                       "An additive pose that changes nothing."),
             AnimationPoseRule::AnyAdditive),
    WithAsset(GraphNode(AnimationNodeKind::Pose, AnimationClipNodeKey, "Play Clip", PoseCategory,
                        ClipPins, &GeneratedType<AnimationClipNodeProperties>::Schema),
              &CollectClip),
    WithAsset(GraphNode(AnimationNodeKind::Pose, AnimationBlendNodeKey, "Play Blend", PoseCategory,
                        BlendPins, &GeneratedType<AnimationBlendNodeProperties>::Schema),
              &CollectBlend),
    WithRule(GraphNode(AnimationNodeKind::Pose, AnimationTwoWayBlendNodeKey, "Blend Two Poses",
                       PoseBlendCategory, TwoWayBlendPins, nullptr, "Weight 0 gives A, 1 gives B."),
             AnimationPoseRule::SameAsInputs),
    WithRule(GraphNode(AnimationNodeKind::Pose, AnimationApplyAdditiveNodeKey, "Apply Additive",
                       PoseBlendCategory, ApplyAdditivePins),
             AnimationPoseRule::ApplyAdditive),
    GraphNode(AnimationNodeKind::SavePose, AnimationSavePoseNodeKey, "Save Pose", PoseCategory,
              SavePosePins, &GeneratedType<AnimationSavedPoseProperties>::Schema,
              "Names a pose so that several places can use it. It is evaluated once."),
    GraphNode(AnimationNodeKind::UsePose, AnimationUsePoseNodeKey, "Use Saved Pose", PoseCategory,
              PoseSourcePins, &GeneratedType<AnimationSavedPoseProperties>::Schema),
};

} // namespace

Span<const AnimationNodeType> GraphNodes() noexcept {
    return GraphTable;
}

} // namespace rocks::animation_nodes
