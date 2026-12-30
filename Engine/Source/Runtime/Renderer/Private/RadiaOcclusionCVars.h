#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RadiaOcclusionSettings;

// 짧은 거리 AO 설정(render.radia.short_range_ao.* — Docs/Design/Renderer 37.5n절 8)을 등록한다
// (RegisterRadiaCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRadiaOcclusionCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RadiaOcclusionSettings RadiaOcclusionSettingsFromCVars() noexcept;

} // namespace rocks::render
