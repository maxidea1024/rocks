#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RadiaProbeSettings;

// 화면 probe 설정(render.radia.probe.* — Docs/Design/Renderer 37.5m절 7)을 등록한다
// (RegisterRadiaCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRadiaProbeCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RadiaProbeSettings RadiaProbeSettingsFromCVars() noexcept;

} // namespace rocks::render
