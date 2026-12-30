// Radia world probe 캐시의 버퍼 배치다(Docs/Design/Renderer 37.5n절 3). 채우는 쪽은
// Radia/RadiaWorldProbe*.rsf, 읽는 쪽은 Radia/RadiaWorldProbeSampling.rsh, 크기를 정하는 쪽은
// Renderer/RadiaWorldProbeLayout이다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RADIA_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RADIA_CONSTANT inline constexpr rocks::uint32
#endif

ROCKS_RADIA_CONSTANT RadiaWorldProbeMaxClipmaps = 6u;

// ---- 칸 표: 칸마다 uint 하나 ----
// 맨 위 bit가 켜져 있으면 읽을 수 없다: 자리는 있으나 추적하기 전이거나, 표시만 되었거나, 없다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeUnreadable = 0x80000000u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeMarked = ~1u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeNone = ~0u;

// ---- probe 상태: uint 칸 ----
// 내준 자리의 수, 빈 자리 목록의 길이, 지난 갱신이 끝날 때 남은 자리의 수다. 그 뒤로 probe마다
// 하나씩인 배열이 셋이다: 빈 자리 목록, 마지막으로 쓴 때, 마지막으로 추적한 때(0이면 없다).
ROCKS_RADIA_CONSTANT RadiaWorldProbeStateTaken = 0u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeStateFree = 1u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeStateSpare = 2u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeStateHeadUints = 4u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeStateArrays = 3u;

// ---- 작업: uint 칸 ----
// 급한 정도마다의 비용이다. 0이 가장 급하다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeRankCount = 16u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkCosts = 0u;
// 일부만 추적하는 정도와, 거기에 쓸 비용, 거기서 달라고 한 비용이다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkLastRank = 16u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkLastBudget = 17u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkLastSpent = 18u;
// 1이면 처음 추적하는 probe를 모두 절반 해상도로 추적한다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkCoarse = 19u;
// 추적하는 probe와 타일의 수다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkTraces = 20u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkTiles = 21u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeWorkUints = 24u;

// probe 하나를 추적하는 비용이다. 절반 해상도와 온전한 해상도다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeCoarseCost = 1u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeFineCost = 4u;

// ---- 추적 목록: probe마다 uint 둘 ----
// clipmap << 18 | z << 12 | y << 6 | x와, 절반 해상도 표지 << 31 | probe 번호다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeCellBits = 6u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeCellMask = 63u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTraceCoarse = 0x80000000u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTraceUints = 2u;

// ---- 타일 목록: 타일 y << 20 | 타일 x << 16 | 추적 목록의 번호 ----
// 타일은 광선 8 × 8개다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeTileRays = 8u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTileXShift = 16u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTileYShift = 20u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTileMask = 15u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTileTraceMask = 0xFFFFu;

// ---- 표: float4 칸 ----
// (clipmap 수, 격자의 한 변, atlas 한 변의 probe 수, probe마다의 광선 한 변)과, (구 재투영의 반지름
// ÷ 시작 거리, 빛에 곱해 노출을 빼는 배율, 1 ÷ 빛 atlas의 크기, 0)이다. clipmap 수가 0이면 world
// probe가 없다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeTableCounts = 0u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTableReading = 1u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeTableHead = 2u;
// clipmap마다 (카메라에 상대적인 모서리(cm), 칸의 크기)와, (지난 칸 = 이번 칸 + 이 값, 광선이
// 시작하는 거리)다.
ROCKS_RADIA_CONSTANT RadiaWorldProbeClipmapCorner = 0u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeClipmapMoved = 1u;
ROCKS_RADIA_CONSTANT RadiaWorldProbeClipmapRows = 2u;

// ---- RadiaWorldProbeRoot.worldProbeUpdate.w의 표지 ----
ROCKS_RADIA_CONSTANT RadiaWorldProbeFlagFilter = 1u;

ROCKS_SHADER_STATIC_ASSERT(RadiaWorldProbeWorkLastRank ==
                               RadiaWorldProbeWorkCosts + RadiaWorldProbeRankCount,
                           "the costs are the first work entries");

#undef ROCKS_RADIA_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
