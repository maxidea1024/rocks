// surface cache가 추적하는 directional 광원의 그림자 격자 배치다(Docs/Design/Renderer 37.5i절).
// 채우는 쪽은 Renderer/RadiaShadowGrid(격자 표)와 Radia/RadiaShadow*.rsf(목록), 읽는 쪽은
// Radia/RadiaLightShadow.rsf다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RADIA_SHADOW_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RADIA_SHADOW_CONSTANT inline constexpr rocks::uint32
#endif

// 격자 수와, 격자 한 변의 타일 수의 상한이다. 한 변의 타일 수는 늘 64의 배수다.
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowMaxGrids = 4u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowMaxTilesPerSide = 256u;
// 객체가 걸치는 자리를 먼저 적는 타일 묶음의 한 변이다.
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowBlockTiles = 8u;

// ---- 격자 표: 격자마다 float4 넷. 중심은 첫 view의 카메라다 ----
// 광원 평면의 두 축(xyz)과 반 크기(cm), 한 변의 타일 수다.
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowGridAxisX = 0u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowGridAxisY = 1u;
// 광원 쪽 단위 벡터(xyz)와 첫 타일 번호다.
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowGridToLight = 2u;
// 광원 번호다(나머지는 0).
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowGridLight = 3u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowGridFloat4Count = 4u;

// ---- 묶음 목록: 묶음마다 uint 둘(목록 번호, 격자 << 16 | 묶음 y << 8 | 묶음 x) ----
// 목록 번호는 거리장 객체의 번호이거나, 지형이면 RadiaHeightfieldEntry | 카드
// 번호(RadiaSceneLayout.h)다.
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowBlockUints = 2u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowBlockGridShift = 16u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowBlockYShift = 8u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowBlockMask = 255u;

// ---- 타일: uint 셋(목록의 시작, 객체 수, 쓴 수) ----
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowTileStart = 0u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowTileCount = 1u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowTileWritten = 2u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowTileUints = 3u;
// 목록이 넘쳐 쓸 수 없는 타일의 시작이다.
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowNoList = ~0u;

// ---- 상태: uint 칸 ----
// 달라고 한 묶음 수(칸 수를 넘을 수 있다)와, 달라고 한 목록 칸 수다.
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowStateBlocks = 0u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowStateListed = 1u;
ROCKS_RADIA_SHADOW_CONSTANT RadiaShadowStateUints = 4u;

ROCKS_SHADER_STATIC_ASSERT(RadiaShadowMaxTilesPerSide / RadiaShadowBlockTiles <=
                               RadiaShadowBlockMask + 1u,
                           "block coordinates fit in eight bits");

#undef ROCKS_RADIA_SHADOW_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
