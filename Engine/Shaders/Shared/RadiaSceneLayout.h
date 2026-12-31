// Radia 장면 표의 배치다(Docs/Design/Renderer 37.5f절 4.1 — UE LumenCardCommon.ush). 채우는 쪽은
// Renderer/RadiaSceneTables, 읽는 쪽은 Radia/RadiaSceneCommon.rsh다. 칸은 uint이고 실수는 그 bit를
// 적는다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RADIA_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RADIA_CONSTANT inline constexpr rocks::uint32
#endif

// ---- surface cache ----
// 물리 페이지의 한 변(texel)과, 이 단계까지는 페이지 하나를 나눠 쓴다.
ROCKS_RADIA_CONSTANT RadiaScenePageSize = 128u;
ROCKS_RADIA_CONSTANT RadiaSceneSharedPageLevel = 7u;
// 가장 작은 자리의 한 변(texel)이다. 표본 자리의 단위다.
ROCKS_RADIA_CONSTANT RadiaSceneTileSize = 8u;

// ---- 카드 표: 카드마다 uint4 일곱 ----
// 원점 상위(xyz)와 플래그(w)다.
ROCKS_RADIA_CONSTANT RadiaCardOriginHigh = 0u;
// 행 셋이다: 카드 축 x·y·z의 world 성분 하나(xyz)와 원점 하위의 그 성분(w).
ROCKS_RADIA_CONSTANT RadiaCardAxes = 1u;
// 가장 거친 단계의 페이지 수(x | y << 16)와 표 자리(xy), 가장 고운 단계의 것(zw)이다.
ROCKS_RADIA_CONSTANT RadiaCardPages = 4u;
// 카드 공간의 가운데(xyz)와, 카드 축마다의 카드 공간 축(w — 축 × 2 + 부호, 3 bit씩)이다.
ROCKS_RADIA_CONSTANT RadiaCardLocalCenter = 5u;
// 카드 축마다의 반 크기(xyz)와, 가장 거친 단계의 texel 하나가 덮는 반 크기의 평균(w)이다.
ROCKS_RADIA_CONSTANT RadiaCardExtent = 6u;
ROCKS_RADIA_CONSTANT RadiaCardUint4Count = 7u;
// 플래그다: 축마다 단계 낮춤(bit 0·8), 방향(16), 광원 채널(20), bit 셋.
ROCKS_RADIA_CONSTANT RadiaCardBiasYShift = 8u;
ROCKS_RADIA_CONSTANT RadiaCardDirectionShift = 16u;
ROCKS_RADIA_CONSTANT RadiaCardLightingChannelsShift = 20u;
// 자리를 가진 카드다. 없는 카드에서는 표면을 읽을 수 없다.
ROCKS_RADIA_CONSTANT RadiaCardVisible = 1u << 24u;
ROCKS_RADIA_CONSTANT RadiaCardHeightfield = 1u << 25u;
ROCKS_RADIA_CONSTANT RadiaCardFarField = 1u << 26u;

// ---- 메시 카드 표: 인스턴스에 놓은 카드 묶음마다 uint4 여섯 ----
// 원점 상위(xyz)다.
ROCKS_RADIA_CONSTANT RadiaMeshCardsOriginHigh = 0u;
// 행 셋이다: 카드 공간 축 하나의 world 방향(xyz)과 원점 하위의 한 성분(w).
ROCKS_RADIA_CONSTANT RadiaMeshCardsAxes = 1u;
// 첫 카드, 카드 수와 플래그, 방향 0·1의 카드 mask다.
ROCKS_RADIA_CONSTANT RadiaMeshCardsRange = 4u;
// 방향 2–5의 카드 mask다.
ROCKS_RADIA_CONSTANT RadiaMeshCardsMasks = 5u;
ROCKS_RADIA_CONSTANT RadiaMeshCardsUint4Count = 6u;
ROCKS_RADIA_CONSTANT RadiaMeshCardsCountMask = 65535u;
ROCKS_RADIA_CONSTANT RadiaMeshCardsHeightfield = 1u << 16u;
ROCKS_RADIA_CONSTANT RadiaMeshCardsMostlyTwoSided = 1u << 17u;

// ---- 페이지 표: 가상 페이지마다 uint2 ----
// x = 표본 자리(12 bit씩, RadiaSceneTileSize 단위)와 표본 단계(4 bit씩 — 0이면 읽을 것이 없다), y =
// 표본 페이지다.
ROCKS_RADIA_CONSTANT RadiaPageSampleMask = 4095u;
ROCKS_RADIA_CONSTANT RadiaPageSampleYShift = 12u;
ROCKS_RADIA_CONSTANT RadiaPageLevelXShift = 24u;
ROCKS_RADIA_CONSTANT RadiaPageLevelYShift = 28u;
ROCKS_RADIA_CONSTANT RadiaPageLevelMask = 15u;

// ---- 카드 페이지 표: 가상 페이지마다 uint4 셋(번호는 페이지 표와 같다) ----
// 카드 번호, 그 단계의 표 자리, 자리 크기(texel 16 bit씩 — 0이면 자리가 없다), 그 단계의 타일 수(16
// bit씩)다.
ROCKS_RADIA_CONSTANT RadiaCardPageOwner = 0u;
// 덮는 카드 UV와 atlas UV의 상자(min xy, max xy)다.
ROCKS_RADIA_CONSTANT RadiaCardPageCardRect = 1u;
ROCKS_RADIA_CONSTANT RadiaCardPageAtlasRect = 2u;
ROCKS_RADIA_CONSTANT RadiaCardPageUint4Count = 3u;

// ---- 인스턴스 표: GPU Scene 행 → 메시 카드 번호 ----
ROCKS_RADIA_CONSTANT RadiaNoMeshCards = ~0u;

// ---- 지형 목록: 카드를 둔 지형마다 uint 둘 ----
// 카드 번호와 bit 둘이다. 지형 bit는 언제나 켜져 있다: 객체 번호와 섞은 목록에서 지형의 카드를
// 가려낸다.
ROCKS_RADIA_CONSTANT RadiaHeightfieldCard = 0u;
// GPU Scene 행이다.
ROCKS_RADIA_CONSTANT RadiaHeightfieldRow = 1u;
ROCKS_RADIA_CONSTANT RadiaHeightfieldUints = 2u;
ROCKS_RADIA_CONSTANT RadiaHeightfieldEntry = 1u << 31u;
ROCKS_RADIA_CONSTANT RadiaHeightfieldCastShadow = 1u << 30u;
ROCKS_RADIA_CONSTANT RadiaHeightfieldCardMask = (1u << 30u) - 1u;

// ---- atlas로 옮기는 페이지(Radia/RadiaSurfaceUpdate.rsf)의 플래그 ----
// 표면이 없는 texel을 이웃으로 채운다.
ROCKS_RADIA_CONSTANT RadiaSurfacePageDilated = 1u;

ROCKS_SHADER_STATIC_ASSERT(RadiaCardUint4Count == RadiaCardExtent + 1u,
                           "the extent is the last card row");
ROCKS_SHADER_STATIC_ASSERT(RadiaScenePageSize == 1u << RadiaSceneSharedPageLevel,
                           "a shared page is one page");

#undef ROCKS_RADIA_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
