// 지형 레코드 배치다(Docs/Design/Renderer 45.2.7절 TNR1b1). 그리는 지형 component마다 장면 자원
// terrainData(RGBA32Float typed)에 레코드 하나를 두고, 정점 입력 Terrain(TNR1b2)이 그리기 상수
// vertexInputRecord 위치에서 읽는다. C++ 채우기(Renderer PackTerrainRecord)와 HLSL이 같은 번호를
// 쓴다. 정수값은 정수값 float다. 배치를 바꾸면 45.2.7절·셰이더·채우기를 함께 바꾼다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_TERRAIN_RECORD_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_TERRAIN_RECORD_CONSTANT inline constexpr rocks::uint32
#endif

// heightmap UV scale·bias다(UE HeightmapUVScaleBias).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordHeightmapScaleBiasFloat4 = 0;
// weightmap UV scale·bias다(UE WeightmapUVScaleBias).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordWeightmapScaleBiasFloat4 = 1;
// (heightmap subsection offset u·v, weightmap subsection offset x, subsection 칸 수)다(UE
// SubsectionOffsetParams).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordSubsectionOffsetFloat4 = 2;
// (subsection 정점 수, 1 / subsection 칸 수, layer UV 이동 x·y)다(UE
// SubsectionSizeVertsLayerUVPan).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordSubsectionSizeFloat4 = 3;
// (subsection 수, 마지막 LOD, component LOD bias, 1 / LOD 섞기 범위)다(UE NumSubsections·LastLOD·
// InvLODBlendRange).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordLodFloat4 = 4;
// (LOD 그룹 offset, 그룹 격자 min x·y, 그룹 격자 size x)다(UE LandscapeContinuousLODParameters).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordGroupFloat4 = 5;
// (그룹 격자 size y, 격자 좌표 x·y, weightmap subsection offset y)다(UE ComponentBaseX·Y).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordGridFloat4 = 6;
// (heightmap 폭, 높이, 1 / 폭, 1 / 높이)다(UE HeightmapTextureSize).
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordHeightmapSizeFloat4 = 7;
// 레코드 하나의 float4 수다.
ROCKS_TERRAIN_RECORD_CONSTANT TerrainRecordFloat4Count = 8;

ROCKS_SHADER_STATIC_ASSERT(TerrainRecordHeightmapSizeFloat4 + 1 == TerrainRecordFloat4Count,
                           "the terrain record layout must end with the heightmap size float4");

#undef ROCKS_TERRAIN_RECORD_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
