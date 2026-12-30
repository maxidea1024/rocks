#pragma once

#include <Base/Types.h>

namespace rocks {

// 한 섹션 안에서 지나간 부분이다(Docs/Design/AnimationComposition 5.2절).
struct AnimationCompositionRange {
    uint32 section = 0;
    // 타임라인 위치(초)다. 역재생이면 begin > end다.
    float begin = 0.0f;
    float end = 0.0f;
    // begin에 있던 경과 시간(초)이다. enteredAt과 같으면 이 섹션에 막 들어왔다.
    double elapsedAtBegin = 0.0;

    // 아래 셋은 섹션을 지나는 동안 바뀌지 않아 경과 시간을 어떻게 나눠 불러도 같다.
    // 이 섹션에 들어온 경과 시간(초)과 그때의 위치다. 시작점의 섹션이면 0과 시작 위치다.
    double enteredAt = 0.0;
    float enteredPosition = 0.0f;
    // 이 섹션을 떠나는 경과 시간(초)이다.
    double leavesAt = 0.0;
};

} // namespace rocks
