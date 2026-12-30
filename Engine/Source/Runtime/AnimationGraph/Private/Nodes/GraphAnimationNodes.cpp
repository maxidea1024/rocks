#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationGraphValue.generated.h>
#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/Nodes/AnimationParameterProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationParameterProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.h>
#include <Meta/GeneratedType.h>

// 파라미터, 상수, 결과, 저장한 pose 노드다(Docs/Design/AnimationGraph 13.4·13.5절). 실행기가 직접
// 다루므로 함수가 없다.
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
