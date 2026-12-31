#pragma once

#include <AnimationGraph/AnimationNodeType.h>

namespace rocks::editor {

// 자세를 내는 종류의 노드인지다(Docs/Design/AnimationGraph 28.3절). 실행 표시가 pose 노드로 다루고,
// 자세를 지켜볼 수 있는 노드다. 결과, 값, 상태와 전이의 상자는 아니다.
constexpr bool IsAnimationPoseSource(AnimationNodeKind kind) noexcept {
    switch (kind) {
    case AnimationNodeKind::Pose:
    case AnimationNodeKind::SavePose:
    case AnimationNodeKind::UsePose:
    case AnimationNodeKind::StateMachine:
    case AnimationNodeKind::InputPose:
    case AnimationNodeKind::CallGraph:
    case AnimationNodeKind::TransitionSource:
    case AnimationNodeKind::TransitionTarget:
        return true;
    default:
        return false;
    }
}

} // namespace rocks::editor
