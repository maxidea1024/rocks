#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// anti-aliasing 방식·upscale 필터·SMAA 설정(render.anti_aliasing.*·upscale.*·smaa.*)이다
// (Docs/Design/Renderer 53.8절 FU8). 값은
// FillPostAntiAliasingSettings(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterAntiAliasingCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
