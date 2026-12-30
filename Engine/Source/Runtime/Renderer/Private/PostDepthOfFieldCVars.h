#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 설정 render.depth_of_field.*다(Docs/Design/Renderer 51.5.2절 PP2). 값은
// FillViewDepthOfFieldSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterDepthOfFieldCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
