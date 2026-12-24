#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 렌더러가 motion vector(velocity)를 내는 방식이다(UE ENiagaraRendererMotionVectorSetting —
// Docs/Design/Plume/10-Renderers.ko.md 10.2절).
ROCKS_ENUM()
enum class PlumeRendererMotionVectorSetting : uint8 {
    // 프로젝트 렌더 기본값(PlumeRenderDefaults::motionVector)을 따른다.
    AutoDetect = 0,
    // 이전 프레임 속성(Particles.Previous.*)으로 정점 이전 위치를 계산한다.
    Precise = 1,
    // 위치 − 속도 × Δt로 근사한다.
    Approximate = 2,
    // velocity를 쓰지 않는다(카메라 움직임만).
    Disable = 3,
};

} // namespace rocks
