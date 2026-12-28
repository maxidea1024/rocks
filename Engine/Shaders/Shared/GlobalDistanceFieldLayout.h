// 전역 거리장의 배치다(Docs/Design/Renderer 37.5c절). 만드는 쪽은
// DistanceField/GlobalDistanceField*.rsf와 GlobalDistanceFieldGpu, 읽는 쪽은
// DistanceField/GlobalDistanceFieldCommon.rsh다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT inline constexpr rocks::uint32
#endif

ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldMaxClipmaps = 6u;
// 거리를 담는 폭(표면의 안팎으로 voxel 수)이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldInfluenceVoxels = 4u;

// ---- page: 8³ voxel이고 이웃과 겹치지 않는 것은 축마다 7개다(양 끝 voxel이 page의 두 면에 있다)
// ----
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldPageSize = 8u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldUniquePageSize = 7u;
// coverage page의 texel 수와, texel 하나가 덮는 voxel 수다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldCoveragePageSize = 4u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldCoverageStep = 2u;
// atlas의 X·Y page 수다. 번호는 X가 가장 빠르다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldAtlasPagesPerAxis = 128u;
// 객체를 거르는 cull 칸 하나의 축마다 page 수다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldCellPages = 4u;

// ---- page 표: page마다 word 하나다 ----
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldNoPage = ~0u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldPageIndexMask = 0xFFFFFFu;
// coverage가 1보다 작은 곳이 있는 page다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldPageCoverageBit = 0x80000000u;

// ---- 갱신하는 층: 움직이지 않는 객체만, 움직일 수 있는 객체만(움직이지 않는 층 위에 놓는다), 모든
// 객체 ----
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldLayerStatic = 0u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldLayerMoving = 1u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldLayerAll = 2u;

// ---- 간접 인자 버퍼 둘: dispatch마다 word 셋이다. 고르기 pass가 앞의 둘을, page pass가 뒤의 셋을
// 쓴다 ----
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldCellArguments = 0u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldPageArguments = 12u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldCompositeArguments = 0u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldReturnArguments = 12u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldPageObjectArguments = 24u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldArgumentBytes = 36u;

// ---- 객체 격자(37.5j절 3): page마다 칸, 칸마다 가까운 객체 넷(거리 << 24 | GPU Scene 행, 작은
// 것부터) ----
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectCellsPerAxis = 4u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectCells = 64u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectsPerCell = 4u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectCellBytes = 16u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldNoObject = ~0u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectRowMask = 0xFFFFFFu;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectDistanceShift = 24u;
// 칸의 밖으로 이만큼(반 voxel 단위) 떨어진 표면까지 적는다. 표본이 카드를 고르는 폭과 같다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectRangeHalfVoxels = 3u;

// ---- 지형(37.5s절 3): 묶음마다의 목록에서 지형 하나의 float4들이다. 위치는 clipmap 중심에
// 상대적이다 ---- heightmap에서 subsection (0, 0)의 첫 texel(xy)과, 다음 subsection까지의 texel
// 수(zw)다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainTexels = 0u;
// local 한 칸의 texel 수, subsection의 칸 수, 한 변의 subsection 수, 구멍 channel(없으면 -1)이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainQuads = 1u;
// 구멍 텍스처의 UV scale(xy)과 시작(zw)이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainHoleScaleBias = 2u;
// world → local의 세 열과, local → world의 세 열이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainWorldToLocal = 3u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainLocalToWorld = 6u;
// 상자의 중심과 반 크기다. w는 world 1 cm의 local 길이(X, Y)다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainCenter = 9u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainExtent = 10u;
// 구멍 UV의 subsection 이동(xy), 껍질의 두께(cm, z)다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainHoleOffset = 11u;
// GPU Scene 행의 아래 16 bit와 위 bit(xy), 쓰임새 bit(z)다. 모두 정수값 float다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainRow = 12u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainFloat4Count = 13u;
// 쓰임새다. 거리장에 거리를 쓰는 지형과, Radia 카드가 있어 객체 격자에 드는 지형이다(37.5s절
// RDD168).
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainInField = 1u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldTerrainHasCard = 2u;

// ---- 그룹 크기 ----
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldObjectGroupSize = 64u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldGridGroupSize = 256u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldPageGroupSize = 64u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldVoxelGroupSize = 4u;
// page 하나를 합치는 그룹 수다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldGroupsPerPage = 8u;

// clipmap 하나가 받는 갱신 상자의 최대 수다(넘으면 전체를 갱신한다).
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldMaxUpdateBoxes = 1024u;
// 갱신 상자 하나의 float4 수다: clipmap 중심에 상대적인 중심(xyz)과 반 크기(xyz)다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldUpdateBoxFloat4Count = 2u;
// mip을 퍼뜨리는 단계 수다. 첫 단계는 page를 읽는다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldMipSteps = 5u;

// ---- 읽는 쪽의 상수(Buffer<float4> globalDistanceFieldClipmaps) ----
// clipmap 수, 축마다 page 수, 읽을 page 표의 시작, mip이 담는 폭의 배율이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldHeadCounts = 0u;
// 1 ÷ page atlas의 texel 수(xyz)와 축마다 mip texel 수다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldHeadPageAtlas = 1u;
// 1 ÷ coverage atlas의 texel 수(xyz)와, page를 읽는 mip 값의 상한이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldHeadCoverageAtlas = 2u;
// 추적이 표면을 넓히는 배율(coverage 1, coverage 0)과, coverage가 0인 곳의 최소 걸음 배율이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldHeadTrace = 3u;
// coverage가 낮은 곳을 통과시키는 문턱(걸음마다, 광선마다)이다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldHeadDither = 4u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldHeadFloat4Count = 5u;
// 카메라에 상대적인 중심(xyz)과 반 크기(w)다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldClipmapCenter = 0u;
// page 표를 감싸 읽는 시작(xyz, page 수)과 voxel 하나의 크기(cm, w)다.
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldClipmapScroll = 1u;
ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT GlobalDistanceFieldClipmapFloat4Count = 2u;

ROCKS_SHADER_STATIC_ASSERT((GlobalDistanceFieldCoveragePageSize - 1u) *
                                   GlobalDistanceFieldCoverageStep <
                               GlobalDistanceFieldPageSize,
                           "a coverage page fits its distance page");

#undef ROCKS_GLOBAL_DISTANCE_FIELD_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
