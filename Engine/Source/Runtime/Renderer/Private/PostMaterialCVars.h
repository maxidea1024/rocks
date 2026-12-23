#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 설정 render.post_materials*다(Docs/Design/Renderer 51.9.6절 PP6c). 값은
// FillViewPostMaterialSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterPostMaterialCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
