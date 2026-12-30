#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct IdleMovableShadowSettings;

// 움직이지 않는 Movable 진단의 설정(render.shadow.idle_movable_* — Docs/Design/Renderer 43.5h절)을
// 등록한다(RegisterRendererSystemCVars가 부른다). Release는 등록하지 않는다. 오류:
// context.Register의 오류.
Result<void> RegisterIdleMovableShadowCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이고, Release는 늘 끔이다.
IdleMovableShadowSettings IdleMovableShadowSettingsFromCVars() noexcept;

} // namespace rocks::render
