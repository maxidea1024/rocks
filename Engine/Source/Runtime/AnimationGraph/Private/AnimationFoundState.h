#pragma once

#include <Base/Types.h>

namespace rocks {

struct AnimationStateMachine;

namespace animation_nodes {

class StateMachineNode;

} // namespace animation_nodes

// 이름으로 찾은 상태다.
struct AnimationFoundState {
    const animation_nodes::StateMachineNode* node = nullptr;
    const AnimationStateMachine* machine = nullptr;
    uint32 state = 0;
};

} // namespace rocks
