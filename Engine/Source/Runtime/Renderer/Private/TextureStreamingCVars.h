#pragma once

#include <Config/CVar.h>
#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

// 설정 render.texture_streaming.*와 render.texture_group.*다(Docs/Design/TextureStreaming
// 5.7.5·5.10.2절). 값은 TextureStreamingSettingsFromCVars(Renderer/RendererSettings.h)로 읽는다.
namespace rocks::render {

namespace texture_streaming_cvars_detail {

// 텍스처 품질 묶음(quality.texture)이 등급마다 값을 정하는 설정이다.
extern CVar<int32> PoolSizeVar;
extern CVar<bool> LimitToVramVar;
extern CVar<float> BoostVar;
extern CVar<int32> MaxUploadsVar;

} // namespace texture_streaming_cvars_detail

// 설정을 등록한다(RegisterRendererSettings가 부른다). 오류: context.Register의 오류.
Result<void> RegisterTextureStreamingCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
