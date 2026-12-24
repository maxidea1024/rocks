#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// convolution bloom 설정(render.bloom.screen_percentage·cache_kernel)이다(Docs/Design/Renderer
// 51.8.11절 PP5c). 값은 FillViewBloomSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterBloomCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
