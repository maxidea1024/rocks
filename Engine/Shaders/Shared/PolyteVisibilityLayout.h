// Polyte visibility buffer와 섹션 상태 표의 배치다(Docs/Design/Polyte 5.5–5.6·6.3절).
#pragma once

#include "PolyteLayout.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_VISIBILITY_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_VISIBILITY_CONSTANT inline constexpr rocks::uint32
#endif

// ---- visibility buffer(R64Uint)의 픽셀 ----
// 위 32 bit는 reversed-Z 깊이의 float bit이고, 아래 32 bit는 삼각형 번호(0) | 보이는 목록의 자리 +
// 1(7)이다. 0은 빈 픽셀이다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisibilityTriangleBits = 7u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisibilityTriangleMask = 127u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisibilityMaxClusters = (1u << 25u) - 1u;

// ---- 래스터 ----
// 픽셀 하나를 나누는 고정소수 단위의 수다. 하드웨어의 16.8과 같다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSubpixelBits = 8u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSubpixels = 1u << 8u;
// 소프트웨어로 채우는 삼각형이 한 축으로 덮는 픽셀 수의 한계다. 모서리식이 32 bit 정수에 든다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSoftwareMaxPixels = 64u;
// 소프트웨어 래스터의 그룹 하나가 cluster 하나를 맡는 thread 수다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterGroupSize = 64u;
// 하드웨어 래스터의 인스턴스 하나가 그리는 정점 수다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteClusterDrawVertices = PolyteLayoutMaxTriangles * 3u;
// brick 하나의 화면 사각형과, voxel cluster 하나가 그리는 정점 수다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteBrickDrawVertices = 6u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVoxelDrawVertices =
    PolyteLayoutMaxBricks * PolyteBrickDrawVertices;

// ---- 간접 인자(PolyteRasterArguments)의 byte 자리 ----
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterDispatchOffset = 0u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterDrawOffset = 16u;
// 이번 단계에 더해진 cluster(소프트웨어와 하드웨어) 전체를 thread 하나씩으로 나눈 dispatch다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterAddedDispatchOffset = 32u;
// 지금까지 고른 cluster(Main과 Post, 소프트웨어와 하드웨어) 전체를 그리는 draw다(6.5.1절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterEveryDrawOffset = 48u;
// 이번 단계에 더해진 하드웨어 voxel cluster의 draw다(10.6.2절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterVoxelDrawOffset = 64u;
// PolyteRasterEveryDrawOffset과 같은 cluster를 brick의 사각형으로 그리는 draw다. 보이는 voxel
// cluster가 없으면 인스턴스가 0이다(10.8절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterEveryVoxelDrawOffset = 80u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteRasterArgumentWords = 24u;

// ---- 섹션 상태(PolyteSections): 섹션마다 uint 하나 ----
// 줄의 시작 + 1은 GPU Scene 항목 WorldOffset의 w다. 0이면 표가 없고 모든 섹션의 상태는 0이다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionTwoSided = 1u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionHidden = 2u;
// velocity에 화소 애니메이션 표시를 쓴다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionPixelAnimation = 4u;
// 깊이를 머티리얼 셰이더가 정한다. 고정 기능 래스터가 건너뛰고 bin마다 따로 그린다(5.7절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionMaterialRaster = 8u;
// 편집기의 선택 깊이가 뺀다(Docs/Design/Renderer 49.10절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionNotOutlined = 16u;
// 머티리얼이 표면을 민다. PolyteSectionMaterialRaster도 함께 선다. cluster 목록 대신 작은 삼각형의
// 목록으로 그린다(9.4절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionDisplaced = 32u;
// 그림자에서만 숨긴다(메시 섹션의 castShadow 끔 — Docs/Design/Renderer 26.5절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionNoShadow = 64u;
// 머티리얼이 깊이를 정하는 까닭이 거리로 꺼지는 WPO뿐이다. PolyteSectionMaterialRaster도 함께 선다.
// WPO가 꺼진 인스턴스는 고정 기능으로 그린다(Docs/Design/Polyte 5.7.4절).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionOffsets = 128u;
// 섹션마다의 값 세 word는 상태 앞에 거꾸로 있다: 줄의 시작 − 1 − PolyteSectionValueWords × (섹션 +
// 1)부터다. 처음 둘은 UV 밀도(cm ÷ UV 1, 채널 0–3의 half 넷)다. 셋째는 변위가 사라지는 깊이(float,
// 9.4.2절)다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionValueWords = 3u;
// 인스턴스 배율이 1이고 거리 1 cm에 있는 1 cm가 픽셀 하나인 view의 cm다. 0이면 어디서도 평평하게
// 그리지 않고, 음수면 그림자에서만 그리지 않는다(크기가 깊이다).
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionFlatDepthWord = 2u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionDensityWords = 2u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteSectionDensityChannels = 4u;

// ---- 내보내기 카메라(PolyteExportCamera): float4 행 ----
// jitter를 포함한 현재, jitter 없는 현재와 이전의 카메라 상대 world → clip(네 행씩), 그리고 두
// 카메라 위치의 상위와 하위다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportClip = 0u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportClipNoJitter = 4u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportPreviousClip = 8u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportCameraHigh = 12u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportCameraLow = 13u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportPreviousCameraHigh = 14u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportPreviousCameraLow = 15u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteExportCameraFloat4Count = 16u;

// ---- 시각화의 종류(PolyteVisualization과 같은 값) ----
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeTriangles = 1u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeClusters = 2u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeRasterMode = 3u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeMask = 4u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeGroups = 5u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeInstances = 6u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizePages = 7u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeRasterBins = 8u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeShadingBins = 9u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeMaterialCount = 10u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeOverdraw = 11u;
// 화면을 칸으로 나눈다. 첫 칸은 원래 화면이고, 그 뒤의 칸 n은 종류 n이다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeOverview = 12u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeFallback = 13u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteVisualizeAssemblyParts = 14u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteOverviewColumns = 4u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteOverviewRows = 3u;

// ---- Fallback의 상자 목록(PolyteFallbackBoxes): 상자마다 uint 둘 ----
// GPU Scene 행과 색(sRGB RGBA8, R이 하위)이다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteFallbackBoxWords = 2u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteFallbackBoxVertices = 36u;
// 상자를 자기 화면의 카메라로 그린다(PolyteFallbackCamera): world → clip과 clip → world의 행(카메라
// 상대), 카메라 위치의 상위와 하위다.
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteFallbackClip = 0u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteFallbackInverseClip = 4u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteFallbackCameraHigh = 8u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteFallbackCameraLow = 9u;
ROCKS_POLYTE_VISIBILITY_CONSTANT PolyteFallbackCameraFloat4Count = 10u;

ROCKS_SHADER_STATIC_ASSERT(PolyteVisibilityTriangleMask + 1u == PolyteLayoutMaxTriangles,
                           "a pixel names every triangle of a cluster");
ROCKS_SHADER_STATIC_ASSERT(PolyteVisibilityMaxClusters == (~0u >> PolyteVisibilityTriangleBits),
                           "a pixel names every place of the visible list");

ROCKS_SHADER_STATIC_ASSERT(PolyteOverviewColumns* PolyteOverviewRows == PolyteVisualizeOverview,
                           "the overview has a tile for the screen and for every kind before it");
ROCKS_SHADER_STATIC_ASSERT(PolyteRasterArgumentWords * 4u == PolyteRasterEveryVoxelDrawOffset + 16u,
                           "the voxel draw of every cluster is the last raster argument");

#undef ROCKS_POLYTE_VISIBILITY_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
