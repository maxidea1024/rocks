#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 렌즈·필름 설정(render.scene_color_fringe.*·film_grain.*·lens_flare.*·lens_distortion.*)이다
// (Docs/Design/Renderer 51.7.2절 PP4). 값은 FillViewLensSettings(Renderer/RendererSettings.h)로
// 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterLensCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
