// Radia surface cache 조명의 버퍼 배치다(Docs/Design/Renderer 37.5h절). 채우는 쪽과 읽는 쪽은
// Renderer/RadiaLightingGpu와 Radia/RadiaLighting*.rsf다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RADIA_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RADIA_CONSTANT inline constexpr rocks::uint32
#endif

// 조명을 갱신하는 타일의 한 변(texel)과 texel 수다.
ROCKS_RADIA_CONSTANT RadiaLightingTileSize = 8u;
ROCKS_RADIA_CONSTANT RadiaLightingTileTexels = 64u;
// 타일마다 고르는 광원 수의 상한이다.
ROCKS_RADIA_CONSTANT RadiaTileMaxLights = 8u;

// ---- 타일: 페이지 번호 << 8 | 타일 y << 4 | 타일 x ----
ROCKS_RADIA_CONSTANT RadiaTilePageShift = 8u;
ROCKS_RADIA_CONSTANT RadiaTileYShift = 4u;
ROCKS_RADIA_CONSTANT RadiaTileMask = 15u;

// ---- view 표: view마다 float4 여덟 ----
// 카메라의 상위와 하위(xyz), 절두체 평면(안쪽 법선, 거리 + 여유)이다. 쓰지 않는 평면은 (0, 0, 0, 큰
// 값)이다.
ROCKS_RADIA_CONSTANT RadiaLightingMaxViews = 4u;
ROCKS_RADIA_CONSTANT RadiaLightingViewCameraHigh = 0u;
ROCKS_RADIA_CONSTANT RadiaLightingViewCameraLow = 1u;
ROCKS_RADIA_CONSTANT RadiaLightingViewPlanes = 2u;
ROCKS_RADIA_CONSTANT RadiaLightingViewPlaneCount = 6u;
ROCKS_RADIA_CONSTANT RadiaLightingViewFloat4Count = 8u;

// ---- 고르기 상태: uint 칸 ----
// 급한 순서의 칸마다의 타일 수다.
ROCKS_RADIA_CONSTANT RadiaLightingBucketCount = 16u;
ROCKS_RADIA_CONSTANT RadiaLightingStateBuckets = 0u;
// 이번에 비추는 마지막 칸과, 그 칸에서 받는 타일 수의 상한이다.
ROCKS_RADIA_CONSTANT RadiaLightingStateLastBucket = 16u;
ROCKS_RADIA_CONSTANT RadiaLightingStateLastBucketLimit = 17u;
// 그 칸에서 지금까지 달라고 한 타일 수와, 고른 타일 수다.
ROCKS_RADIA_CONSTANT RadiaLightingStateLastBucketTiles = 18u;
ROCKS_RADIA_CONSTANT RadiaLightingStateTiles = 19u;
// view마다 타일과 광원의 짝 수다.
ROCKS_RADIA_CONSTANT RadiaLightingStateLightTiles = 20u;
ROCKS_RADIA_CONSTANT RadiaLightingStateUints = 24u;
// 한 번도 비추지 않은 페이지가 기다린 것으로 보는 프레임 수다.
ROCKS_RADIA_CONSTANT RadiaLightingNeverLitFrames = 2048u;

// ---- 페이지 갱신 표: 페이지마다 uint 넷 ----
// 마지막으로 직접광을 비춘 프레임(0이면 비춘 적이 없다)과, 비춘 횟수다.
ROCKS_RADIA_CONSTANT RadiaPageDirectFrame = 0u;
ROCKS_RADIA_CONSTANT RadiaPageDirectCount = 1u;
// 간접광의 그 프레임과, 비춘 횟수 | 시간 누적에 센 수 << 24다. 센 수는 이력이 없으면 0이다.
ROCKS_RADIA_CONSTANT RadiaPageIndirectFrame = 2u;
ROCKS_RADIA_CONSTANT RadiaPageIndirectCount = 3u;
ROCKS_RADIA_CONSTANT RadiaPageUpdateUints = 4u;
ROCKS_RADIA_CONSTANT RadiaPageHistoryShift = 24u;
ROCKS_RADIA_CONSTANT RadiaPageCountMask = 0xFFFFFFu;

// ---- 타일마다의 광원: uint 아홉 ----
// 광원 수 | 추적하는 view << 8과, 광원 번호 여덟이다.
ROCKS_RADIA_CONSTANT RadiaTileLightsViewShift = 8u;
ROCKS_RADIA_CONSTANT RadiaTileLightsUints = 9u;
// 짝마다의 가려짐이다: texel마다 8 bit.
ROCKS_RADIA_CONSTANT RadiaLightVisibilityUints = 16u;

// ---- 간접 dispatch 인자: 개수마다 둘(원소 64개마다 묶음 하나, 원소마다 묶음 하나) ----
ROCKS_RADIA_CONSTANT RadiaLightingArgumentsBytes = 24u;
ROCKS_RADIA_CONSTANT RadiaLightingArgumentsPerElement = 12u;

// ---- 다시 찍은 페이지: 페이지마다 uint4 셋 ----
// atlas의 왼쪽 위(x | y << 16), 캡처 atlas의 왼쪽 위, 크기, 옛 조명의 종류다.
ROCKS_RADIA_CONSTANT RadiaMovePageCorners = 0u;
// 덮는 카드 UV의 상자(min xy, max xy)다.
ROCKS_RADIA_CONSTANT RadiaMovePageCardRect = 1u;
// 페이지 번호, 옛 단계(x | y << 16), 옛 페이지 목록의 첫 칸이다.
ROCKS_RADIA_CONSTANT RadiaMovePageSource = 2u;
ROCKS_RADIA_CONSTANT RadiaMovePageUint4Count = 3u;
// 옛 조명의 종류다(C++ RadiaLightingSource와 같다).
ROCKS_RADIA_CONSTANT RadiaMoveNone = 0u;
ROCKS_RADIA_CONSTANT RadiaMoveSamePlace = 1u;
ROCKS_RADIA_CONSTANT RadiaMovePreviousLevel = 2u;

ROCKS_SHADER_STATIC_ASSERT(RadiaLightingViewFloat4Count ==
                               RadiaLightingViewPlanes + RadiaLightingViewPlaneCount,
                           "the planes are the last view rows");
ROCKS_SHADER_STATIC_ASSERT(RadiaLightingStateUints ==
                               RadiaLightingStateLightTiles + RadiaLightingMaxViews,
                           "the light tile counters are the last state entries");
ROCKS_SHADER_STATIC_ASSERT(RadiaTileLightsUints == RadiaTileMaxLights + 1u,
                           "one header and the lights");
ROCKS_SHADER_STATIC_ASSERT(RadiaLightVisibilityUints * 4u == RadiaLightingTileTexels,
                           "eight bits for one texel");

#undef ROCKS_RADIA_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
