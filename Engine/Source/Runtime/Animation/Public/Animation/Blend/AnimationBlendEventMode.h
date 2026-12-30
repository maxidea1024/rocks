#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 블렌드에서 이벤트를 낼 표본이다(UE ENotifyTriggerMode와 같은 순서·뜻 —
// Docs/Design/AnimationBlend 6.3절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendEventMode : uint8 {
    // 가중이 있는 모든 표본이다.
    AllSamples ROCKS_ENUMERATOR(DisplayName = "All Animations") = 0,
    // 가중이 가장 큰 표본 하나다(기본값).
    HighestWeight ROCKS_ENUMERATOR(DisplayName = "Highest Weighted Animation") = 1,
    // 이벤트를 내지 않는다.
    None = 2
};

// AnimationBlendEventMode 값의 수다.
inline constexpr uint32 AnimationBlendEventModeCount = 3;

} // namespace rocks
