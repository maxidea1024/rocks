#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/RadiaCardView.h>
#include <Renderer/VirtualTexturePage.h>
#include <RendererShaders/VirtualTextureShaderParameters.h>

namespace rocks::render {

struct RuntimeVirtualTextureShape;

// 런타임 가상 텍스처의 페이지 하나를 위에서 내려다보는 직교 카메라다(Docs/Design/VirtualTexture
// 6.1절 — UE RuntimeVirtualTexture::RenderPage). 화면의 오른쪽은 U, 아래는 V가 커지는 쪽이고
// 테두리까지 담는다. origin은 격자에서 이 타일의 왼쪽 위 texel이다. 자체 카메라와 행렬의 규칙이
// Radia 카드와 같아 그 타입을 함께 쓴다.
//
// 사용 예(그릴 페이지마다):
//   const RadiaCardView view = MakeRuntimeVirtualTexturePageView(surface.shape, page, origin);
//   ViewConstants constants;
//   MakeRuntimeVirtualTexturePageViewConstants(view, gridSize, views[0].constants, constants);
ROCKS_RENDERER_API RadiaCardView
MakeRuntimeVirtualTexturePageView(const RuntimeVirtualTextureShape& shape,
                                  const VirtualTexturePage& page, IntVec2 origin) noexcept;

// 그 카메라의 View 상수다. 시간처럼 view와 상관없는 값은 scene(장면의 한 view)에서 온다. gridSize는
// 타일들을 그리는 중간 텍스처의 크기다.
ROCKS_RENDERER_API void MakeRuntimeVirtualTexturePageViewConstants(const RadiaCardView& view,
                                                                   IntVec2 gridSize,
                                                                   const ViewConstants& scene,
                                                                   ViewConstants& out) noexcept;

// 머티리얼이 읽는 페이지의 값이다(6.3절).
ROCKS_RENDERER_API RuntimeVirtualTexturePassConstants MakeRuntimeVirtualTexturePassConstants(
    const RuntimeVirtualTextureShape& shape, const VirtualTexturePage& page) noexcept;

} // namespace rocks::render
