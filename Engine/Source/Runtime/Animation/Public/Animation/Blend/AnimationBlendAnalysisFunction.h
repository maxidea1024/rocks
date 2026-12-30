#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 클립에서 축의 값을 재는 방법이다(UE Persona의 Blend Space Analysis와 같은 뜻 —
// Docs/Design/AnimationBlend 10.4절). 재는 범위는 AnimationBlendAnalysis의 구간이다. 번호는 저장
// 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendAnalysisFunction : uint8 {
    // 재지 않는다(기본값).
    None = 0,
    // 평균 위치다(cm).
    Position = 1,
    // 처음에서 끝까지 간 거리다(cm).
    DeltaPosition = 2,
    // 평균 속도다(cm/s).
    Velocity = 3,
    // 평균 각속도다(도/s).
    AngularVelocity = 4,
    // 평균 방향이다(도).
    Orientation = 5,
    // 처음과 끝의 방향 차이다(도).
    DeltaOrientation = 6,
    // 방향이 바뀌는 평균 빠르기다(도/s).
    OrientationRate = 7
};

// AnimationBlendAnalysisFunction 값의 수다.
inline constexpr uint32 AnimationBlendAnalysisFunctionCount = 8;

} // namespace rocks
