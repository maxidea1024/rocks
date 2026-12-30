#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <IgnisCore/Atlas/LightmapMipChain.h>

namespace rocks::ignis {

// 라이트맵 atlas의 mip을 만들고 빈 texel을 채운다(Docs/Design/Ignis 14.15.9절 — UE
// GenerateLightmapMipsAndDilateColor).
//
// - texels: 사슬 전체의 RGBA8 byte다. 부르는 쪽이 mip 0을 채워 두고 나머지를 이 함수가 채운다.
// - mapped: mip 0의 texel마다 덮였으면 0이 아닌 값이다.
//
// 거친 mip은 덮인 texel만 평균하고, 빈 texel은 이웃의 값과 더 거친 mip의 값으로 채운다. 덮음도
// mip마다 평균하고 버리므로, 덮인 texel에서 아주 먼 texel은 채우지 못하고 0으로 남는다(UE와 같다).
// mip 0의 덮인 texel은 바꾸지 않는다.
//
// 실패: InvalidArgument(배열 크기가 다름), OutOfMemory.
ROCKS_IGNISCORE_API ErrorCode GenerateLightmapMips(const LightmapMipChain& chain,
                                                   Span<uint8> texels, Span<const uint8> mapped,
                                                   Allocator& scratch) noexcept;

// 정적 그림자 atlas에 같은 일을 한다(UE FShadowMap2D::EncodeSingleTexture). 거리장이므로 texel의
// byte마다 덮음이 따로이고, 빈 texel은 이웃 하나의 값을 그대로 쓴다. 이웃이 모두 비었으면 0이다.
//
// - bytesPerTexel: 1(G8)이나 4(RGBA8)다.
// - mapped: mip 0의 byte마다 덮였으면 0이 아닌 값이다.
//
// 실패: InvalidArgument(배열 크기나 bytesPerTexel이 다름), OutOfMemory.
ROCKS_IGNISCORE_API ErrorCode GenerateShadowMips(const LightmapMipChain& chain,
                                                 uint32 bytesPerTexel, Span<uint8> texels,
                                                 Span<const uint8> mapped,
                                                 Allocator& scratch) noexcept;

} // namespace rocks::ignis
