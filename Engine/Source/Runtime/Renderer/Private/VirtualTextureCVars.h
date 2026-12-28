#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RuntimeVirtualTextureSettings;

// 런타임 가상 텍스처의 설정(render.virtual_texture.* — Docs/Design/VirtualTexture 3.7절)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterVirtualTextureCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다. 예산은 게임의 것이다(UseEditorVirtualTextureBudget).
RuntimeVirtualTextureSettings VirtualTextureSettingsFromCVars() noexcept;

} // namespace rocks::render
