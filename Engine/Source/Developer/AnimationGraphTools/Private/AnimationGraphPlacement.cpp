#include "AnimationGraphPlacement.h"

namespace rocks {

Optional<AnimationGraphRole> AnimationRoleOf(const nodegraph::Graph& graph) noexcept {
    Optional<AnimationGraphRole> role;
    if (graph.role == nodegraph::GraphRole::Main) {
        role.Emplace(AnimationGraphRole::Main);
        return role;
    }

    if (graph.role != nodegraph::GraphRole::DomainDefined) {
        return role;
    }

    const auto domainRole = static_cast<AnimationGraphRole>(graph.domainRole);
    switch (domainRole) {
    case AnimationGraphRole::StateMachine:
    case AnimationGraphRole::State:
    case AnimationGraphRole::Condition:
    case AnimationGraphRole::Transition:
        role.Emplace(domainRole);
        break;
    case AnimationGraphRole::Main:
        break;
    }

    return role;
}

bool CanPlaceAnimationNode(AnimationGraphRole role, const AnimationNodeType& type) noexcept {
    const bool isTransition = role == AnimationGraphRole::Transition;
    const bool isCondition = role == AnimationGraphRole::Condition;
    const bool makesPose =
        isTransition || role == AnimationGraphRole::Main || role == AnimationGraphRole::State;
    const AnimationValueUse use = isTransition  ? AnimationValueUse::TransitionPose
                                  : isCondition ? AnimationValueUse::Condition
                                                : AnimationValueUse::Pose;
    switch (type.kind) {
    case AnimationNodeKind::Parameter:
    case AnimationNodeKind::Constant:
        return makesPose || isCondition;
    case AnimationNodeKind::Value:
        return (makesPose || isCondition) && CanUseAnimationValue(type.placement, use);
    case AnimationNodeKind::Pose:
    case AnimationNodeKind::SavePose:
    case AnimationNodeKind::UsePose:
    case AnimationNodeKind::Output:
    case AnimationNodeKind::CallGraph:
        return makesPose;
    case AnimationNodeKind::InputPose:
        // 상태에서는 저장한 pose로 읽는다(19.2절).
        return role == AnimationGraphRole::Main;
    case AnimationNodeKind::StateMachine:
        // 섞는 동안에만 사는 상태 기계는 쓸 데가 드물고, 평가가 재귀가 된다(17.4절).
        return makesPose && !isTransition;
    case AnimationNodeKind::TransitionSource:
    case AnimationNodeKind::TransitionTarget:
        return isTransition;
    case AnimationNodeKind::State:
    case AnimationNodeKind::StateJunction:
    case AnimationNodeKind::StateAlias:
    case AnimationNodeKind::StateEntry:
    case AnimationNodeKind::StateTransition:
        return role == AnimationGraphRole::StateMachine;
    case AnimationNodeKind::ConditionOutput:
        return isCondition;
    }

    return false;
}

} // namespace rocks
