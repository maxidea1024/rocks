// Radia 화면 probe의 버퍼와 텍스처 배치다(Docs/Design/Renderer 37.5m절 3). 채우는 쪽과 읽는 쪽은
// Radia/RadiaProbe*.rsf, 크기를 정하는 쪽은 Renderer/RadiaProbeLayout이다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RADIA_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RADIA_CONSTANT inline constexpr rocks::uint32
#endif

// 타일 하나에 더 놓는 probe 수의 상한과, 더 놓을지 보는 자리의 한 변이다.
ROCKS_RADIA_CONSTANT RadiaProbeMaxExtraPerTile = 8u;
ROCKS_RADIA_CONSTANT RadiaProbeCandidatesPerAxis = 4u;
// probe마다의 광선 수의 상한(16 × 16)이다.
ROCKS_RADIA_CONSTANT RadiaProbeMaxRays = 256u;

// ---- 타일 머리: 더 놓은 수 << 24 | 첫 번호 ----
ROCKS_RADIA_CONSTANT RadiaProbeHeaderCountShift = 24u;
ROCKS_RADIA_CONSTANT RadiaProbeHeaderFirstMask = 0xFFFFFFu;

// ---- 광선 정보: 단계 << 16 | y << 8 | x. 단계 1의 좌표는 두 배로 나눈 격자의 것이다 ----
ROCKS_RADIA_CONSTANT RadiaProbeRayYShift = 8u;
ROCKS_RADIA_CONSTANT RadiaProbeRayLevelShift = 16u;
ROCKS_RADIA_CONSTANT RadiaProbeRayMask = 0xFFu;

// ---- 맞은 거리: 거리(cm)의 float bit에서 아래 둘을 뺀 것 | 표지 ----
ROCKS_RADIA_CONSTANT RadiaProbeHitFound = 1u;
ROCKS_RADIA_CONSTANT RadiaProbeHitMoving = 2u;
ROCKS_RADIA_CONSTANT RadiaProbeHitFlags = 3u;

// ---- 간접 dispatch 인자의 자리(byte) ----
// 더 놓은 probe(thread 하나씩), probe(묶음 하나씩), 광선(thread 하나씩)이다.
ROCKS_RADIA_CONSTANT RadiaProbeExtraArguments = 0u;
ROCKS_RADIA_CONSTANT RadiaProbeGroupArguments = 12u;
ROCKS_RADIA_CONSTANT RadiaProbeRayArguments = 24u;
ROCKS_RADIA_CONSTANT RadiaProbeArgumentBytes = 36u;
// 화면에서 끝나지 않은 광선의 목록에서 한 칸의 byte 수(texel x | y << 16, 거리)다.
ROCKS_RADIA_CONSTANT RadiaProbeRemainingBytes = 8u;

// ---- RadiaProbeRoot.probeControl.y의 표지 ----
// 법선과 셰이딩 모델을 GBuffer에서 읽는다(아니면 깊이에서 법선을 구한다).
ROCKS_RADIA_CONSTANT RadiaProbeFlagGBuffer = 1u;
ROCKS_RADIA_CONSTANT RadiaProbeFlagImportance = 2u;
// 지난 프레임의 probe, 지난 프레임의 장면 색과 깊이, 장면 velocity가 있다.
ROCKS_RADIA_CONSTANT RadiaProbeFlagPreviousProbes = 4u;
ROCKS_RADIA_CONSTANT RadiaProbeFlagPreviousScene = 8u;
ROCKS_RADIA_CONSTANT RadiaProbeFlagVelocity = 16u;
// 지난 프레임의 확산 간접광과 깊이가 있다(RadiaGatherTemporal).
ROCKS_RADIA_CONSTANT RadiaProbeFlagPreviousGather = 32u;
// 그 간접광에 짧은 거리 AO의 칸이 있다(37.5n절 7).
ROCKS_RADIA_CONSTANT RadiaProbeFlagPreviousOcclusion = 64u;
// GBuffer D가 있다. clear coat의 바닥 법선도 담고 있다(37.5o절 4.2).
ROCKS_RADIA_CONSTANT RadiaProbeFlagCustomData = 128u;
ROCKS_RADIA_CONSTANT RadiaProbeFlagClearCoatBottomNormal = 256u;
// 반사(37.5o절 5·6)에서 거리장에 맞은 자리의 장면 색을 읽는다, 거리장의 밖에서 화면을 다시
// 추적한다, 지난 프레임의 반사와 깊이가 있다.
ROCKS_RADIA_CONSTANT RadiaReflectionFlagHitColor = 512u;
ROCKS_RADIA_CONSTANT RadiaReflectionFlagDistant = 1024u;
ROCKS_RADIA_CONSTANT RadiaReflectionFlagHistory = 2048u;

// ---- 확산 간접광 텍스처(radiaGather)의 칸 ----
// view 사각형 크기의 칸을 위에서부터 앞면, 뒷면, 거친 반사(GBuffer가 있는 view만), 짧은 거리 AO(켠
// view만)로 쓴다.
ROCKS_RADIA_CONSTANT RadiaGatherBackRow = 1u;
ROCKS_RADIA_CONSTANT RadiaGatherRoughRow = 2u;

#undef ROCKS_RADIA_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
