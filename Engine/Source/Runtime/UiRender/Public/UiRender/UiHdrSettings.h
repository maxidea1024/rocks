#pragma once

#include <Core/Result.h>
#include <UiCore/Rendering/UiHdrOutput.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

// 설정 render.hdr.ui.*를 등록한다(Docs/Design/Renderer 51.8.17절 — UiRender 모듈의
// RegisterSettings가 부른다). 오류: context.Register의 오류.
ROCKS_UIRENDER_API Result<void> RegisterUiHdrSettings(config::ConfigContext& context) noexcept;

// render.hdr.ui.* 값과 준 값으로 창의 HDR 설정을 만든다. 설정을 등록하기 전이면 기본값이다.
// enabled와 paperWhiteNits는 렌더러 설정(render.hdr.enable·paper_white)이라 부르는 쪽이 준다.
//
// 사용 예(게임 lane, 프레임마다):
//   renderer.SetHdrOutput(ui::ReadUiHdrOutput(render::HdrOutputSetting(),
//                                             render::HdrPaperWhiteSetting(),
//                                             ui::UiHdrEncoding::Hdr10));
ROCKS_UIRENDER_API UiHdrOutputSettings ReadUiHdrOutput(bool enabled, float paperWhiteNits,
                                                       UiHdrEncoding encoding) noexcept;

} // namespace rocks::ui
