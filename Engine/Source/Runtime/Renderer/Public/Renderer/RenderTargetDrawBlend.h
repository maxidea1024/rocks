#pragma once

#include <Graphics/PipelineState.h>
#include <Renderer/TranslucencyComposition.h>

namespace rocks::render {

// 머티리얼을 render target에 그릴 때의 블렌드다(Docs/Design/RenderTargetTexture 7.2절).
// 장면의 반투명 블렌드(TranslucentBlendFor)와 달리
// 대상의 α에 덮은 정도를 쌓는다. thin은 ThinTranslucentBlendOf의 결과이고 None이 아니면 mode보다
// 먼저다.
//
// 사용 예:
//   state.blend[0] = RenderTargetDrawBlend(traits.blendMode, ThinTranslucentBlend::None);
ROCKS_RENDERER_API graphics::ColorTargetBlend
RenderTargetDrawBlend(BlendMode mode, ThinTranslucentBlend thin) noexcept;

} // namespace rocks::render
