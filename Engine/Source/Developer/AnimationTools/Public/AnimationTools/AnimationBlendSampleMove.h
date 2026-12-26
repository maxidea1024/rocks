#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 블렌드 초안에서 표본 하나를 옮길 자리다(Docs/Design/AnimationBlend 10.3.1절).
struct AnimationBlendSampleMove {
    uint32 sample = 0;
    // 축 값이다. 축이 하나면 y는 보지 않는다.
    Vec2 position{};
};

} // namespace rocks
