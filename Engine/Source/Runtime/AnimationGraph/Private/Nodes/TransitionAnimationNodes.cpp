#include "../AnimationActiveTransition.h"
#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationNodeKeys.h>

// 전이 그래프에만 놓는 노드다(Docs/Design/AnimationGraph 17.4절).
namespace rocks::animation_nodes {
namespace {

constexpr StringView TransitionCategory = "Transition";

constexpr AnimationNodePin TransitionPosePins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin TransitionValuePins[] = {
    AnimationOutputPin("Value", AnimationPinType::Float),
};

using TransitionValueFn = float (AnimationValueContext::*)() const noexcept;

template <TransitionValueFn Read>
void EvaluateTransitionValue(AnimationValueContext& context, const void*, ValueInputs,
                             ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat((context.*Read)());
}

template <TransitionValueFn Read>
constexpr AnimationNodeType TransitionValueNode(StringView key, StringView displayName,
                                                StringView tooltip) noexcept {
    AnimationNodeType type = ValueNode(key, displayName, TransitionCategory, TransitionValuePins,
                                       &EvaluateTransitionValue<Read>, tooltip);
    type.placement = AnimationNodePlacement::Transitions;
    return type;
}

// 상태 기계가 자세를 주므로 함수가 없다.
constexpr AnimationNodeType TransitionPoseNode(AnimationNodeKind kind, StringView key,
                                               StringView displayName,
                                               StringView tooltip) noexcept {
    AnimationNodeType type;
    type.key = key;
    type.kind = kind;
    type.placement = AnimationNodePlacement::Transitions;
    type.pins = TransitionPosePins;
    type.displayName = displayName;
    type.category = TransitionCategory;
    type.tooltip = tooltip;
    return type;
}

constexpr AnimationNodeType TransitionTable[] = {
    TransitionPoseNode(AnimationNodeKind::TransitionSource, AnimationTransitionSourceNodeKey,
                       "Source Pose", "The pose that the transition leaves."),
    TransitionPoseNode(AnimationNodeKind::TransitionTarget, AnimationTransitionTargetNodeKey,
                       "Destination Pose", "The pose of the state that the transition enters."),
    TransitionValueNode<&AnimationValueContext::TransitionSeconds>(
        AnimationTransitionSecondsNodeKey, "Transition Time",
        "Seconds since the transition started."),
    TransitionValueNode<&AnimationValueContext::TransitionDuration>(
        AnimationTransitionDurationNodeKey, "Transition Duration",
        "Seconds that the transition takes."),
    TransitionValueNode<&AnimationValueContext::TransitionFraction>(
        AnimationTransitionFractionNodeKey, "Transition Fraction",
        "The part of the transition that has passed, from 0 to 1."),
    TransitionValueNode<&AnimationValueContext::TransitionAlpha>(
        AnimationTransitionAlphaNodeKey, "Transition Alpha",
        "The transition fraction with the easing of the transition applied."),
};

} // namespace

Span<const AnimationNodeType> TransitionNodes() noexcept {
    return TransitionTable;
}

} // namespace rocks::animation_nodes
