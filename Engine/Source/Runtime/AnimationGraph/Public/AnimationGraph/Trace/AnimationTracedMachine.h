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
    // 지금 상태다. 분기점에 머물면 비어 있다.
    Name state;
    // 지금 상태에 머문 시간(초)이다.
    double seconds = 0.0;
};

} // namespace rocks
