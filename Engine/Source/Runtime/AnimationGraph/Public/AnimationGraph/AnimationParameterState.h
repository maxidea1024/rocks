#pragma once

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueSlot.h>

namespace rocks {

// 재생하고 있는 그래프의 파라미터 하나다(AnimationGraphInstance::Parameter).
struct AnimationParameterState {
    AnimationValueSlot value;
    // 그래프가 선언한 기본값이다.
    AnimationGraphValue defaultValue;
    // 부르는 노드의 핀이 갱신마다 정한다. 그때 value는 마지막 갱신의 값이고 밖에서 바꿀 수 없다.
    bool isGivenByCaller = false;
};

} // namespace rocks
