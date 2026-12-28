#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 설정 render.reflection_capture.lightmap_*다(Docs/Design/Renderer 30.6.8절 RS7e3). 값은
// FillViewReflectionMixingSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterReflectionMixingCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
