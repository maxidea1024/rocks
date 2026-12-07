#pragma once

#include "MetalCommon.h"

#include <GraphicsTypes/PixelFormat.h>

// 픽셀 형식의 Metal 대응 표와 장치 능력이다(Docs/Design/PixelFormat 8.7절, PF4). 능력은 Metal
// feature set 표의 Apple7(Apple silicon Mac) 열을 정적으로 옮기고, 장치마다 다른 것(32비트 float
// 필터, D24S8, ASTC HDR, MSAA 표본 수)만 장치에 묻는다. 형식을 다른 형식으로 바꾸지 않는다.
namespace rocks::graphics::metal {

// format의 Metal 형식이다. 대응이 없으면 MTLPixelFormatInvalid다.
MTLPixelFormat PixelFormatOf(PixelFormat format) noexcept;

// texture 형식의 plane을 viewFormat으로 읽는 view 형식이다(viewFormat은 ResolveTextureViewFormat이
// 확인한 값). 깊이·스텐실의 스텐실 plane은 X32_Stencil8·X24_Stencil8이다. 만들 수 없는 조합이면
// MTLPixelFormatInvalid다.
MTLPixelFormat ViewPixelFormat(PixelFormat texture, uint32 plane, PixelFormat viewFormat) noexcept;

// device에서 format의 능력이다(Multisample 비트는 QuerySampleCounts가 정한다).
PixelFormatCaps QueryFormatCaps(id<MTLDevice> device, PixelFormat format) noexcept;

// format의 MSAA 표본 수 집합이다(비트 n = 2^n). caps에 RenderTarget·DepthStencil이 없으면 0, 있으면
// 1표본 비트와 장치가 받는 2·4·8표본(supportsTextureSampleCount) 비트다.
uint32 QuerySampleCounts(id<MTLDevice> device, PixelFormat format, PixelFormatCaps caps) noexcept;

} // namespace rocks::graphics::metal
