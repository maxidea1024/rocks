#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 렌더러 시스템 설정의 CVar다(Docs/Design/Renderer 53.1절 FU1): 그림자(render.shadow.*), occlusion,
// 반사 capture, screen-space 반사, 광원 atlas. 값은 RendererSystemSettingsFromCVars·
// RendererStartupSettingsFromCVars(Renderer/RendererSystemSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRendererSystemCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
