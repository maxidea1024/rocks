#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 방향을 재는 분석이 쓰는 각이다(UE EAnalysisEulerAxis와 같은 순서·뜻 —
// Docs/Design/AnimationBlend 10.4절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendAnalysisAngle : uint8 {
    Roll = 0,
    Pitch = 1,
    Yaw = 2
};

// AnimationBlendAnalysisAngle 값의 수다.
inline constexpr uint32 AnimationBlendAnalysisAngleCount = 3;

} // namespace rocks
