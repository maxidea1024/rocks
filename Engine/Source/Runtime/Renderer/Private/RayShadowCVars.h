#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RayShadowSettings;

// 광선 추적 그림자 설정(render.ray_shadows.* — Docs/Design/RayScene 7장)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRayShadowCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RayShadowSettings RayShadowSettingsFromCVars() noexcept;

} // namespace rocks::render
