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
        role.Emplace(domainRole);
        break;
    case AnimationGraphRole::Main:
        break;
    }

    return role;
}

bool CanPlaceAnimationNode(AnimationGraphRole role, const AnimationNodeType& type) noexcept {
    const bool makesPose = role == AnimationGraphRole::Main || role == AnimationGraphRole::State;
    const bool isCondition = role == AnimationGraphRole::Condition;
    switch (type.kind) {
    case AnimationNodeKind::Parameter:
    case AnimationNodeKind::Constant:
        return makesPose || isCondition;
    case AnimationNodeKind::Value:
        return (makesPose && type.placement != AnimationNodePlacement::Conditions) ||
               (isCondition && type.placement != AnimationNodePlacement::PoseInputs);
    case AnimationNodeKind::Pose:
    case AnimationNodeKind::SavePose:
    case AnimationNodeKind::UsePose:
    case AnimationNodeKind::Output:
    case AnimationNodeKind::StateMachine:
        return makesPose;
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
