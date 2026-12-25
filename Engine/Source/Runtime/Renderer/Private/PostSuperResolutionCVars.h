#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct PostSuperResolutionSettings;

// temporal super resolution 설정(render.tsr.* — Docs/Design/Renderer 54.1절 TS1)을 등록한다
// (RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterSuperResolutionCVars(config::ConfigContext& context) noexcept;

// 설정 값을 out에 담는다(FillPostAntiAliasingSettings가 부른다). 등록 전이면 기본값이다.
void FillSuperResolutionSettings(PostSuperResolutionSettings& out) noexcept;

} // namespace rocks::render
