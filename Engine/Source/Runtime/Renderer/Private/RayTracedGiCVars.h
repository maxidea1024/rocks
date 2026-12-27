#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RayTracedGiSettings;

// 광선 추적 GI 설정(render.ray_traced_gi.* — Docs/Design/RayScene 9.3.6절)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRayTracedGiCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RayTracedGiSettings RayTracedGiSettingsFromCVars() noexcept;

} // namespace rocks::render
