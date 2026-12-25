#pragma once

#include <Base/Types.h>

namespace rocks {

// 애니메이션 블렌드의 재생 위치(0에서 1)를 한 번 옮긴 결과다(Docs/Design/AnimationBlend 6.1절).
struct AnimationBlendPositionMove {
    double from = 0.0;
    double to = 0.0;
    // 끝에서 처음으로 넘어간 횟수다. 뒤로 가서 처음에서 끝으로 넘어갔으면 음수다.
    int32 loops = 0;
};

} // namespace rocks
