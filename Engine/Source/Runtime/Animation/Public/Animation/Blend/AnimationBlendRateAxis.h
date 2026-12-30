#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 재생 속도를 입력에 맞출 축이다(UE EBlendSpaceAxis와 같은 순서·뜻 — Docs/Design/AnimationBlend
// 5.3절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendRateAxis : uint8 {
    // 맞추지 않는다(기본값).
    None = 0,
    // 첫 축이다.
    First ROCKS_ENUMERATOR(DisplayName = "Horizontal (X) Axis") = 1,
    // 둘째 축이다.
    Second ROCKS_ENUMERATOR(DisplayName = "Vertical (Y) Axis") = 2
};

// AnimationBlendRateAxis 값의 수다.
inline constexpr uint32 AnimationBlendRateAxisCount = 3;

} // namespace rocks
