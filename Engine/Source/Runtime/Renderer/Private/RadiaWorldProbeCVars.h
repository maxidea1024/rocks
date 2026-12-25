#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RadiaWorldProbeSettings;

// world probe 설정(render.radia.world_probe.* — Docs/Design/Renderer 37.5n절 8)을 등록한다
// (RegisterRadiaCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRadiaWorldProbeCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RadiaWorldProbeSettings RadiaWorldProbeSettingsFromCVars() noexcept;

} // namespace rocks::render
