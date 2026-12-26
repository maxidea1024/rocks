#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 바깥에서 자세를 받는 노드가 아니다(AnimationTracedNode::callerInput).
inline constexpr uint32 NoTracedCallerInput = NumericLimits<uint32>::Max();

// 마지막 갱신에 돈 pose 노드 하나다(AnimationGraphTrace::nodes).
struct AnimationTracedNode {
    // AnimationGraphTrace::graphs의 번호와, 그 그래프의 프로그램에서 노드의 번호(Poses)다.
    uint32 graph = 0;
    uint32 node = 0;
    // 주 그래프의 결과에서 차지하는 비율과 root motion의 비율이다.
    float weight = 0.0f;
    float rootMotion = 0.0f;
    // 입력 pose면 자세를 주는 노드의 번호다. 그 노드는 부른 그래프에 있다.
    uint32 callerInput = NoTracedCallerInput;
};

} // namespace rocks
