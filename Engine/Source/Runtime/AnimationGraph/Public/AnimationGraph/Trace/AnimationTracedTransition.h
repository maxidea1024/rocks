#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 마지막 갱신이 끝났을 때 섞고 있던 전이 하나다(AnimationGraphTrace::transitions). 관성 전이처럼
// 섞는 시간이 없는 것은 바로 끝나므로 여기에 없다. 그것은 AnimationTracedMachine의 마지막 길에
// 있다.
struct AnimationTracedTransition {
    // AnimationGraphTrace::machines의 번호다.
    uint32 machine = 0;
    // 떠난 상태와 도착하는 상태다. 번호는 상태 기계 안의 것이다. 분기점을 거쳤으면 from은 그 앞의
    // 상태다.
    uint32 from = 0;
    uint32 to = 0;
    Name fromName;
    Name toName;
    // 섞는 방법을 정한 전이다. 분기점을 거쳤으면 마지막 전이다. 번호는 상태 기계 안의 것이다.
    uint32 transition = 0;
    // 지나온 전이다(AnimationGraphTrace::steps의 범위). 마지막은 transition이다. 편집기 자료가 없는
    // 빌드에서는 마지막 전이만 있다.
    uint32 firstStep = 0;
    uint32 stepCount = 0;
    // 흐른 시간과 섞는 시간(초)이다.
    double seconds = 0.0;
    double duration = 0.0;
    // 도착하는 상태로 간 비율이다(0–1). 전이의 곡선을 적용한 것이다.
    float alpha = 0.0f;
};

} // namespace rocks
