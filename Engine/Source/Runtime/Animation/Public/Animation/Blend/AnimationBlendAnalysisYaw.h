#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 방향을 재는 분석이 Yaw를 구하는 방법이다(UE EEulerCalculationMethod와 같은 순서·뜻 —
// Docs/Design/AnimationBlend 10.4절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendAnalysisYaw : uint8 {
    // 본의 오른쪽 축에서 구한다(기본값). 위나 아래로 크게 겨눠도 안정적이지만, 본이 앞 축 둘레로
    // 돌면 맞지 않는다.
    AimDirection = 0,
    // 본의 앞 축에서 구한다. 거의 바로 위나 아래를 향하면 값이 튄다.
    PointDirection = 1
};

// AnimationBlendAnalysisYaw 값의 수다.
inline constexpr uint32 AnimationBlendAnalysisYawCount = 2;

} // namespace rocks
