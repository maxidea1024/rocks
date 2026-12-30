#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본별 섞기가 층의 커브를 합치는 방법이다. 순서와 뜻이 CurveBlendOption과 같다. 번호는 저장 값이라
// 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationLayerCurveBlend : uint8 {
    // 층에 있는 값이 덮는다.
    Override = 0,
    // 바탕에 없는 커브만 더한다.
    DoNotOverride ROCKS_ENUMERATOR(DisplayName = "Do Not Override") = 1,
    // 가중의 합으로 나눠 섞는다.
    NormalizeByWeight ROCKS_ENUMERATOR(DisplayName = "Normalize By Weight") = 2,
    BlendByWeight ROCKS_ENUMERATOR(DisplayName = "Blend By Weight") = 3,
    // 층의 커브를 쓰지 않는다.
    UseBasePose ROCKS_ENUMERATOR(DisplayName = "Use Base Pose") = 4,
    UseMaxValue ROCKS_ENUMERATOR(DisplayName = "Use Max Value") = 5,
    UseMinValue ROCKS_ENUMERATOR(DisplayName = "Use Min Value") = 6
};

inline constexpr uint32 AnimationLayerCurveBlendCount = 7;

} // namespace rocks
