// 가상 그림자의 맵과 페이지의 배치다(Docs/Design/VirtualShadows 3.1·3.2절). C++와 셰이더가 함께
// 쓴다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_VIRTUAL_SHADOW_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render::virtual_shadow_layout {
#define ROCKS_VIRTUAL_SHADOW_CONSTANT inline constexpr rocks::uint32
#endif

// ---- 맵: mip 0이 페이지 128 × 128, 페이지가 128 × 128 texel이다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageShift = 7u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageTexels = 128u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapPages = 128u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMapTexels = 16384u;
// 마지막 mip은 페이지 하나다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMipCount = 8u;
// 방향광의 이 단계부터 거친 페이지를 늘 둔다(3.4절). 화면의 면이 아닌 곳은 이 단계부터 읽는다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowFirstCoarseStep = 15u;

// ---- 받는 곳 mask: 페이지마다 8 × 8칸, 64 bit다 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMaskCells = 8u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMaskCellTexels = 16u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMaskWords = 2u;

// ---- 페이지 표의 칸 ----
// 풀에서의 페이지 x(0), y(10) | 대신 가리키는 성긴 단계까지의 차이(20) | 상태 bit 넷(28–31)이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTablePageXShift = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTablePageYShift = 10u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTablePageMask = 1023u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTableStepShift = 20u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTableStepMask = 63u;
// 이 단계에 페이지가 있고 이번에 그 층을 그려도 된다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTableDrawStatic = 1u << 28u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTableDrawDynamic = 1u << 29u;
// 이 단계에 페이지가 있다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTableHere = 1u << 30u;
// 이 단계든 성긴 단계든 읽을 페이지가 있다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowTableAny = 1u << 31u;

// ---- 페이지 플래그(3.2절의 피라미드) ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageAllocated = 1u << 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageDynamicUncached = 1u << 1u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageStaticUncached = 1u << 2u;
// 화소가 직접 읽는 페이지다. 없으면 거친 페이지다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageDetail = 1u << 3u;
// 이 칸이 덮는 모든 페이지의 그 층을 버린다(9.3절). 앞의 bit와 달리 위의 칸으로 모으지 않고, 상자를
// 담는 단에만 적는다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageInvalidStatic = 1u << 4u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPageInvalidDynamic = 1u << 5u;

// ---- 풀 ----
// 층: 읽는 층(동적 물체까지 합친 깊이)과 정적 층이다.
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPoolDynamicLayer = 0u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPoolStaticLayer = 1u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPoolLayers = 2u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowPoolMaxRowPages = 128u;

// ---- 래스터 창의 한 변(페이지) — 5.3절 ----
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowSmallWindowPages = 4u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowMiddleWindowPages = 16u;
ROCKS_VIRTUAL_SHADOW_CONSTANT VirtualShadowLargeWindowPages = 32u;

ROCKS_SHADER_STATIC_ASSERT(VirtualShadowPageTexels == 1u << VirtualShadowPageShift,
                           "the page shift must match the page size");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowMapTexels ==
                               VirtualShadowMapPages * VirtualShadowPageTexels,
                           "a map must hold a whole number of pages");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowMapPages == 1u << (VirtualShadowMipCount - 1u),
                           "the last mip must be one page");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowPageTexels ==
                               VirtualShadowMaskCells * VirtualShadowMaskCellTexels,
                           "the receiver mask must cover the page");
ROCKS_SHADER_STATIC_ASSERT(VirtualShadowMaskWords * 32u ==
                               VirtualShadowMaskCells * VirtualShadowMaskCells,
                           "the receiver mask must have one bit for each cell");

#undef ROCKS_VIRTUAL_SHADOW_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render::virtual_shadow_layout
#endif
