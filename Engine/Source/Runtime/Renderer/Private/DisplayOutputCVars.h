#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 표시 출력 설정(render.display.*·render.hdr.*)이다(Docs/Design/Renderer 51.8.15절 PP5d1). 값은
// FillViewDisplayOutput(Renderer/RendererSettings.h)으로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterDisplayOutputCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
