#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RadiaSettings;

// Radia 장면 설정(render.radia.* — Docs/Design/Renderer 37.5f절 3.5)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRadiaCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RadiaSettings RadiaSettingsFromCVars() noexcept;

} // namespace rocks::render
