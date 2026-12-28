#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 프레임 생성 설정(render.frame_generation·render.frame_generation.visualize)이다
// (Docs/Design/Renderer 57.7절 FG4). 값은
// FillFrameGenerationSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterFrameGenerationCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
