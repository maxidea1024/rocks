#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RadiaTranslucencySettings;

// 간접광 볼륨의 설정(render.radia.translucency.* — Docs/Design/Renderer 37.5p절 6)을 등록한다
// (RegisterRadiaCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRadiaTranslucencyCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RadiaTranslucencySettings RadiaTranslucencySettingsFromCVars() noexcept;

} // namespace rocks::render
