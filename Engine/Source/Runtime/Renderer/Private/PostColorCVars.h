#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 색 보정·톤 매핑 LUT·ACES 설정(render.color.*·lut.*·hdr.aces.*)이다(Docs/Design/Renderer 51.8.2절
// PP5a). 값은 FillViewColorSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterColorCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
