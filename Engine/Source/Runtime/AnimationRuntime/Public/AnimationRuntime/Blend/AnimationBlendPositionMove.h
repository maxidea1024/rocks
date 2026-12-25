#pragma once

#include <Base/Types.h>

namespace rocks {

// 한 번의 진행에서 세는 바퀴 수의 상한이다. 더 돌았으면 재생 위치는 맞지만 이벤트와 root motion은
// 이만큼만 낸다.
inline constexpr int32 AnimationBlendMaxLoops = 1000;

// 애니메이션 블렌드의 재생 위치(0에서 1)를 한 번 옮긴 결과다(Docs/Design/AnimationBlend 6.1절).
struct AnimationBlendPositionMove {
    double from = 0.0;
    double to = 0.0;
    // 끝에서 처음으로 넘어간 횟수다. 뒤로 가서 처음에서 끝으로 넘어갔으면 음수다.
    int32 loops = 0;
};

} // namespace rocks
