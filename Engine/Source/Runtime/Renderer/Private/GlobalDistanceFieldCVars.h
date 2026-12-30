#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct GlobalDistanceFieldSettings;

// 전역 거리장 설정(render.distance_fields.global.* — Docs/Design/Renderer 37.5c절 3.5)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterGlobalDistanceFieldCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
GlobalDistanceFieldSettings GlobalDistanceFieldSettingsFromCVars() noexcept;

} // namespace rocks::render
