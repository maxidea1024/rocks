#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 광원의 그림자를 하드웨어 광선 추적으로 구하는지다(UE ECastRayTracedShadow — Docs/Design/RayScene
// 7.1절). 할 수 없는 장치와 Forward+ view에서는 그림자 맵을 쓴다.
ROCKS_ENUM()
enum class RayTracedShadowMode : uint8 {
    // 늘 그림자 맵이다.
    Disabled,
    // CVar render.ray_shadows.enabled를 따른다.
    UseProjectSetting,
    // 프로젝트 설정과 무관하게 켠다.
    Enabled
};

} // namespace rocks
