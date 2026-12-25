#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RadiaReflectionSettings;

// 추적하는 반사의 설정(render.radia.reflection.* — Docs/Design/Renderer 37.5o절 7)을 등록한다
// (RegisterRadiaCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRadiaReflectionCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RadiaReflectionSettings RadiaReflectionSettingsFromCVars() noexcept;

} // namespace rocks::render
