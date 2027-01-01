#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct VirtualShadowSettings;

// 가상 그림자 설정(render.virtual_shadows.* — Docs/Design/VirtualShadows 7.3절)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterVirtualShadowCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
VirtualShadowSettings VirtualShadowSettingsFromCVars() noexcept;

} // namespace rocks::render
