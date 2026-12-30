#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 여러 pose를 섞을 때 애니메이션 속성의 값을 정하는 방식이다(Docs/Design/AnimationRuntime 10.3절).
// 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationAttributeBlendMode : uint8 {
    // 가중으로 섞는다. 글은 섞을 수 없으므로 늘 Override처럼 한다.
    Blend = 0,
    // 가중이 가장 큰 pose의 값을 그대로 쓴다. 번호로 쓰는 정수에 맞다.
    Override = 1
};

// AnimationAttributeBlendMode 값의 수다.
inline constexpr uint32 AnimationAttributeBlendModeCount = 2;

} // namespace rocks
