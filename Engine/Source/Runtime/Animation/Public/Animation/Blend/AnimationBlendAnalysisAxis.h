#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 클립 분석이 쓰는 방향 축이다(UE EAnalysisLinearAxis와 같은 순서·뜻 — Docs/Design/AnimationBlend
// 10.4절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendAnalysisAxis : uint8 {
    PlusX ROCKS_ENUMERATOR(DisplayName = "+X") = 0,
    PlusY ROCKS_ENUMERATOR(DisplayName = "+Y") = 1,
    PlusZ ROCKS_ENUMERATOR(DisplayName = "+Z") = 2,
    MinusX ROCKS_ENUMERATOR(DisplayName = "-X") = 3,
    MinusY ROCKS_ENUMERATOR(DisplayName = "-Y") = 4,
    MinusZ ROCKS_ENUMERATOR(DisplayName = "-Z") = 5
};

// AnimationBlendAnalysisAxis 값의 수다.
inline constexpr uint32 AnimationBlendAnalysisAxisCount = 6;

} // namespace rocks
