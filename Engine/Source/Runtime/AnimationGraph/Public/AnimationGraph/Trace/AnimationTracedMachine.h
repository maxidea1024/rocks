#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 마지막 갱신에 돈 상태 기계 하나다(AnimationGraphTrace::machines).
struct AnimationTracedMachine {
    // 부르는 그래프 안의 것이면 부르는 노드의 이름을 이은 경로다.
    Name path;
    // AnimationGraphTrace::nodes의 번호다.
    uint32 node = 0;
    // 그래프의 프로그램에서 상태 기계의 번호(Machines)다.
    uint32 machine = 0;
    // 지금 상태의 번호다. 분기점에 머물면 그 분기점이다. 상태 기계 안의 번호다.
    uint32 stateIndex = 0;
    // 지금 상태다. 분기점에 머물면 비어 있다.
    Name state;
    // 지금 상태에 머문 시간(초)이다.
    double seconds = 0.0;
    // 지금 상태로 들어올 때 지나온 전이다(AnimationGraphTrace::steps의 범위). 바로 끝난 전이도
    // 있다. 처음 상태에 있거나 편집기 자료가 없는 빌드면 비어 있다.
    uint32 firstStep = 0;
    uint32 stepCount = 0;
};

} // namespace rocks
