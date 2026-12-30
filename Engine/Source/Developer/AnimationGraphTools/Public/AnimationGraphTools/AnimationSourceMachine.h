#pragma once

#include <AnimationGraphTools/AnimationSourceNode.h>
#include <Base/Types.h>

namespace rocks {

// 상태 기계 하나가 어느 노드에서 왔는지와, 그 상태와 전이가 AnimationGraphSourceMap에 있는 범위다.
// 실행 상태(AnimationGraphTrace)의 번호는 상태 기계 안의 번호이므로 첫 번호를 더해 찾는다.
struct AnimationSourceMachine {
    AnimationSourceNode source;
    uint32 firstState = 0;
    uint32 stateCount = 0;
    uint32 firstTransition = 0;
    uint32 transitionCount = 0;
};

} // namespace rocks
