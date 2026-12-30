#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RadiaRayTracingSettings;

// Radia의 하드웨어 광선 추적 설정(render.radia.hardware_ray_tracing.* — Docs/Design/RayScene
// 5.1절)을 등록한다(RegisterRadiaCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRadiaRayTracingCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RadiaRayTracingSettings RadiaRayTracingSettingsFromCVars() noexcept;

} // namespace rocks::render
