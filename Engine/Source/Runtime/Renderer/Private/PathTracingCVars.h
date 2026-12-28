#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct PathTracingSystemSettings;

// 경로 추적 설정(render.path_tracing.* — Docs/Design/RayScene 10.9절)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterPathTracingCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
PathTracingSystemSettings PathTracingSystemSettingsFromCVars() noexcept;

} // namespace rocks::render
