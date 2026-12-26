#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 블렌드 초안에서 표본 하나를 옮길 자리다(Docs/Design/AnimationBlend 10.3.1절).
struct AnimationBlendSampleMove {
    uint32 sample = 0;
    // 축 값이다. 축이 하나면 y는 보지 않는다.
    Vec2 position{};
    // 거짓이면 그 축의 값을 그대로 둔다. 숫자 칸 하나를 고치거나 한 축만 분석할 때 쓴다. 고치지
    // 않은 축의 값이 범위 밖이거나 유한하지 않아도 옮길 수 있고, 그 축은 넓어지지 않는다.
    bool movesX = true;
    bool movesY = true;
};

} // namespace rocks
