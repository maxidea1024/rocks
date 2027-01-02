// 머티리얼 compute 래스터의 목록과 대기열의 배치다(Docs/Design/Polyte 13장). 셰이더는
// Polyte/PolyteMaterialClusters.rsf, Polyte/PolytePatchSplit.rsf,
// BasePass/PolyteMaterialRasterCluster.rsf, BasePass/PolyteMaterialRasterPatch.rsf, C++는
// Renderer/PolyteMaterialClusterGpu와 Renderer/PolytePatchSplitGpu다.
#pragma once

#include "PolyteLayout.h"
#include "PolytePatchTableLayout.h"
#include "PolyteTessellationLayout.h"
#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::polyte_layout {
#define ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT inline constexpr rocks::uint32
#endif

// 그룹 하나의 thread 수다. 웨이브의 크기와 같다(Common/WorkDistribution.rsh).
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteMaterialRasterLanes = 32u;

// ---- compute 목록의 항목: word 둘 ----
// 삼각형 묶음 하나다(13.4.1절). 0: 보이는 목록의 자리, 1: 첫 삼각형(0) | 삼각형 수(8).
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteBatchItemWords = 2u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteBatchItemCountShift = 8u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteBatchItemTriangleMask = 255u;

// ---- 작은 삼각형의 픽셀 범위 ----
// 한 축으로 이만큼을 넘으면 그리지 않는다. 정수 모서리식이 32 bit를 넘지 않게 한다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteMaterialRasterDropPixels = 128u;

// ---- 버퍼 polytePatchSplit ----
// 차례로 카운터, 대기열, 완성 patch, 줄마다의 상태(PolyteShadingLayout.h의
// PolyteBinState), 줄마다 모은 patch다. 줄의 수는 장면마다 다르므로 마지막 둘만 뒤에 둔다.
//
// 카운터: 넣으려 한 대기열 항목과 완성 patch의 수(용량을 넘을 수 있다), 줄에 나눠 준 patch의 수,
// 바로 그린 작은 삼각형, 너무 크거나 카메라 뒤에 걸쳐 픽셀을 잃은 작은 삼각형, 여섯 단계 뒤에도 더
// 나눠야 해서 버린 patch의 수다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitQueued = 0u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitPatches = 1u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitBinned = 2u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitImmediate = 3u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitDropped = 4u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitUnfinished = 5u;
// Post에서도 HZB에 가려져 그리지 않은 patch의 수다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitHidden = 6u;
// 뒤의 줄 상태만 지우는 view가 어느 장치의 버퍼 정렬(256 byte까지)에도 맞게 넓힌다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitHeaderWords = 64u;

// 대기열의 항목: 바탕 삼각형(visibility의 아래 word와 같은 꼴), 꼭짓점 셋이다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteQueuedPatchWords = 4u;
// 완성 patch와 줄마다 모은 patch: 대기열의 자리, 줄 번호 | factor 셋(PolyteTessellationLayout.h의
// PolytePatchRowBits)이다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteFinishedPatchWords = 2u;
// 대기열과 완성 patch의 상한이다. 한 단계가 축 하나의 그룹 수(65,535)에 들도록 UE의 2M보다 조금
// 적다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchQueueCapacity = 65535u * 32u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchQueueStart = PolytePatchSplitHeaderWords;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolyteFinishedPatchStart =
    PolytePatchQueueStart + PolytePatchQueueCapacity * PolyteQueuedPatchWords;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchRowStart =
    PolyteFinishedPatchStart + PolytePatchQueueCapacity * PolyteFinishedPatchWords;
// 한 단계에서 변 하나를 나누는 가장 큰 수다(UE ImmediateSplitLimit).
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitFactor = 8u;
// 래스터 그룹 하나가 차례로 그리는 patch의 수다(UE r.Nanite.MaxPatchesPerGroup). patch마다 thread
// 셋이 바탕 꼭짓점을 읽는다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchesPerGroup = 5u;
// 줄마다의 수를 세고 나누는 CS의 그룹 크기다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchBinGroupSize = 64u;

// ---- 나누기 단계의 간접 인자: 단계마다 word 여덟 ----
// 차례로 dispatch 인자 셋, 이 단계가 읽을 대기열의 항목 수와 시작이다. 버퍼 둘을 번갈아 쓴다: 한
// 단계가 자기 인자를 읽으면서 다음 단계의 인자를 다른 버퍼에 적는다(UE PatchSplitArgs0·1).
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitLevels = 6u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitArgumentWords = 8u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitLevelCount = 3u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitLevelStart = 4u;

// ---- PolytePatchSplitArgsCompute가 만드는 인자 ----
// 첫 단계의 인자(두 버퍼를 모두 채운다)와, 완성 patch를 줄마다 나누는 CS의 인자다.
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitArgsFirst = 0u;
ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT PolytePatchSplitArgsBins = 1u;

ROCKS_SHADER_STATIC_ASSERT(PolyteBatchMaxTriangles == PolyteMaterialRasterLanes,
                           "every lane handles one triangle of a batch");
ROCKS_SHADER_STATIC_ASSERT(PolyteBatchMaxVertices == PolyteMaterialRasterLanes,
                           "every lane computes one vertex of a batch");
ROCKS_SHADER_STATIC_ASSERT(PolyteImmediatePatchWindow < PolyteMaterialRasterLanes,
                           "the other two corners come from the last round of the group");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchesPerGroup * 3u <= PolyteMaterialRasterLanes,
                           "three lanes read the corners of every patch");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchSplitHidden < PolytePatchSplitHeaderWords,
                           "every counter fits in the header");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchQueueCapacity / PolyteMaterialRasterLanes <= 65535u,
                           "the groups of a level fit in one axis of a dispatch");
ROCKS_SHADER_STATIC_ASSERT(PolytePatchTableFactor <= PolytePatchFactorMask,
                           "the factors of a finished patch fit in their bits");

#undef ROCKS_POLYTE_MATERIAL_RASTER_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::polyte_layout
#endif
