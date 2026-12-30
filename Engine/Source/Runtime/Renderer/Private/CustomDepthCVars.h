#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 설정 render.custom_depth*다(Docs/Design/Renderer 51.9.5절 PP6b). 값은
// FillViewCustomDepthSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterCustomDepthCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
