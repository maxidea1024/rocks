// 지형 정점 읽기·LOD·높이 복원이다(Docs/Design/Renderer 45.2.4·45.2.8절 TNR1b2 — UE LandscapeVertexFactory.ush
// GetSectionLod·CalcLOD·GetVertexFactoryIntermediates·GetLandscapeTexCoords를 그대로 옮겼다). 정점 입력 타입
// Terrain의 소스 TerrainVertexInput.rsh가 include한다. 머티리얼 소스를 include하지 않는다(위치 전용 엔진 타입도
// 쓴다).
//
// 자료:
//   정점        UByte4(x, y, subsection x, subsection y) — LOD 0 격자(공유 정점 버퍼, 45.2.7).
//   레코드      sceneResources_terrainData의 MeshDraw.vertexInputRecord부터 float4 TerrainRecordFloat4Count개
//               (/Engine/Shared/TerrainRecordLayout.h — C++ PackTerrainRecord와 같은 번호).
//   LOD 블록    sceneResources_terrainData의 LOD 영역, MeshDraw.instanceListOffset(float 번호)부터(칸마다 연속
//               LOD, 빈 칸 −1 — float 넷을 원소 하나에 담는다, 45.2.9). 그림자 그리기는 그림자를 낳은 주 view의
//               블록 시작을 받는다.
//   instance    레코드의 GPU Scene 행 칸(asuint — 지형은 instance 목록을 쓰지 않는다, 45.2.9).
//   heightmap   TerrainHeightmap(BGRA8 — R·G 높이 16 bit, B·A 법선 x·y), 샘플러 TerrainHeightmapSampler(정점
//               단계 point·clamp, 픽셀 단계 bilinear·clamp — 묶기가 단계마다 값을 정한다).
//
// 위치 전용 pass가 부르는 VertexInputAttributes·GetVertexInputInstanceIndex·VertexInputDrawLimits·
// GetVertexInputLocalPosition·GetVertexInputPreviousLocalPosition을 이 파일이 준다.
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/VertexInput/TerrainHeight.rsh"
#include "/Engine/Shared/TerrainRecordLayout.h"

struct VertexInputAttributes {
    // LOD 0 격자 정점(x, y, subsection x, subsection y)이다(UE FVertexFactoryInput.Position).
    uint4 position : ATTRIBUTE0;
};

// heightmap과 단계별 샘플러다(엔진 예약 이름 — 머티리얼 자원이 아니다, 45.2.3).
Texture2D TerrainHeightmap;
SamplerState TerrainHeightmapSampler;

// 그리기의 지형 레코드다(정점 단계가 쓰는 앞 일곱 칸 — heightmap 크기 칸은 읽지 않고 GPU Scene 행 칸은
// GetVertexInputInstanceIndex가 따로 읽는다).
struct TerrainRecord {
    // heightmap UV scale·bias(UE HeightmapUVScaleBias)다.
    float4 heightmapScaleBias;
    // weightmap UV scale·bias(UE WeightmapUVScaleBias)다.
    float4 weightmapScaleBias;
    // (heightmap subsection offset u·v, weightmap subsection offset x, subsection 칸 수)다(UE
    // SubsectionOffsetParams).
    float4 subsectionOffset;
    // (subsection 정점 수, 1 / subsection 칸 수, layer UV 이동 x·y)다(UE SubsectionSizeVertsLayerUVPan).
    float4 subsectionSize;
    // (subsection 수, 마지막 LOD, component LOD bias, 1 / LOD 섞기 범위)다.
    float4 lod;
    // (그룹 offset, 그룹 격자 min x·y, 그룹 격자 size x)다.
    float4 group;
    // (그룹 격자 size y, 격자 좌표 x·y, weightmap subsection offset y)다.
    float4 grid;
};

float4 TerrainRecordLoad(uint slot) {
    return sceneResources_terrainData.Load(int(MeshDraw.vertexInputRecord + slot));
}

TerrainRecord LoadTerrainRecord() {
    TerrainRecord record;
    record.heightmapScaleBias = TerrainRecordLoad(TerrainRecordHeightmapScaleBiasFloat4);
    record.weightmapScaleBias = TerrainRecordLoad(TerrainRecordWeightmapScaleBiasFloat4);
    record.subsectionOffset = TerrainRecordLoad(TerrainRecordSubsectionOffsetFloat4);
    record.subsectionSize = TerrainRecordLoad(TerrainRecordSubsectionSizeFloat4);
    record.lod = TerrainRecordLoad(TerrainRecordLodFloat4);
    record.group = TerrainRecordLoad(TerrainRecordGroupFloat4);
    record.grid = TerrainRecordLoad(TerrainRecordGridFloat4);
    return record;
}

// 그리기의 GPU Scene 행이다(레코드 칸의 아래·위 16 bit — 45.2.9). instanceId는 쓰지 않는다(지형 그리기는
// instance 1).
uint GetVertexInputInstanceIndex(uint instanceId) {
    const float4 row = TerrainRecordLoad(TerrainRecordInstanceFloat4);
    return uint(row.x) | (uint(row.y) << TerrainRecordGpuRowHighShift);
}

// 지형은 인스턴스마다의 거리 제한이 없다(정점 입력 계약 — StaticMeshVertexFetch.rsh).
float4 VertexInputDrawLimits(GpuSceneInstance instance) {
    return float4(0.0, 0.0, 0.0, 0.0);
}

// 그룹 격자 칸 cell(격자 좌표)의 section LOD다(UE GetSectionLod — min(view LOD + bias, LastLOD), :42–55).
// view LOD bias(UE FarShadowStaticMeshLODBias)는 Rocks에 먼 그림자 cascade가 없어 0이다. 빈 칸(−1)은 이웃
// 섞기의 max가 자기 LOD로 바꾼다(UE는 빈 칸이 0 — 같은 결과, 지형 9.5절). 광선 추적 장면은 더 거친 LOD를 쓰려고
// TERRAIN_SECTION_LOD_BIAS를 정한다(Docs/Design/RayScene 4.8절).
// TERRAIN_VERTEX_FULL_DETAIL을 정의한 pass(TerrainGrassPass.rsf)는 LOD 블록을 읽지 않고 모든 정점을 LOD 0에 둔다.
// TERRAIN_VERTEX_FIXED_LOD를 정의한 pass(RuntimeVirtualTexturePass.rsf)는 LOD 블록 대신 그리기 상수의 LOD 하나를
// 쓴다. 카메라가 움직여도 모양이 같아야 하므로 이웃 LOD와 섞지 않는다.
#ifndef TERRAIN_SECTION_LOD_BIAS
#define TERRAIN_SECTION_LOD_BIAS 0.0
#endif

float TerrainSectionLod(TerrainRecord record, int2 cell) {
#if defined(TERRAIN_VERTEX_FULL_DETAIL)
    return 0.0;
#elif defined(TERRAIN_VERTEX_FIXED_LOD)
    return float(MeshDraw.instanceListOffset & TerrainFixedLodMask);
#else
    const int2 gridMin = int2(record.group.yz);
    const int sizeX = int(record.group.w);
    const int local = (cell.y - gridMin.y) * sizeX + (cell.x - gridMin.x);
    const uint cellIndex = MeshDraw.instanceListOffset + uint(record.group.x) + uint(local);
    const float4 cells = sceneResources_terrainData.Load(int(cellIndex >> 2));
    return min(cells[cellIndex & 3u] + TERRAIN_SECTION_LOD_BIAS, record.lod.y);
#endif
}

// subsection 안 정규화 좌표 xy·subsection 번호의 연속 LOD다(UE CalcLOD — :121–150). 가까운 변의 이웃
// component LOD와 경계 LOD(max(자기, 이웃))를 섞는다. 이웃 좌표는 그룹 격자 안으로 clamp한다.
float TerrainCalcLod(TerrainRecord record, float2 xyLocalToSubsection, float2 subsection) {
#if defined(TERRAIN_VERTEX_FIXED_LOD)
    return TerrainSectionLod(record, int2(record.grid.yz));
#else
    const float2 xy = (xyLocalToSubsection + subsection) / record.lod.x;
    // 변에서 1, 가운데서 0인 섞기 값이다.
    const float2 delta = xy * 2.0 - 1.0;
    const float2 absDelta = abs(delta);
    float blend = max(absDelta.x, absDelta.y);
    blend = saturate(1.0 - (1.0 - blend) * record.lod.w);
    const int2 neighborOffset =
        (absDelta.x > absDelta.y) ? int2(int(sign(delta.x)), 0) : int2(0, int(sign(delta.y)));
    const int2 cell = int2(record.grid.yz);
    const float centerLod = TerrainSectionLod(record, cell);
    const int2 gridMin = int2(record.group.yz);
    const int2 gridSize = int2(int(record.group.w), int(record.grid.x));
    const int2 neighbor = min(gridMin + gridSize - int2(1, 1), max(gridMin, cell + neighborOffset));
    const float edgeLod = max(centerLod, TerrainSectionLod(record, neighbor));
    return (1.0 - blend) * centerLod + blend * edgeLod;
#endif
}

// heightmap texel의 B·A로 local 법선을 만든다(UE :684–685·:397–398).
float3 TerrainDecodeNormal(float2 packed) {
    const float2 normal = packed * 2.0 - 1.0;
    return float3(normal, sqrt(max(1.0 - dot(normal, normal), 0.0)));
}

// 정점 하나의 지형 값이다(UE FVertexFactoryIntermediates).
struct TerrainVertex {
    // LOD 섞은 local 위치(subsection 더하기 전 — UE Intermediates.LocalPosition)다.
    float3 lodPosition;
    // local 위치(subsection 칸을 더한 값 — UE GetLocalPosition)다.
    float3 localPosition;
    // local 법선이다(UE Intermediates.WorldNormal — 이름과 달리 component 공간).
    float3 normal;
    // subsection 번호다(UE InputPosition.zw).
    float2 subsection;
};

// UE GetVertexFactoryIntermediates(:639–688) 그대로: 그리는 LOD의 정점 좌표를 섞은 LOD로 내리고 두 LOD의
// heightmap mip에서 높이·법선을 읽어 MorphAlpha로 섞는다.
TerrainVertex ComputeTerrainVertex(VertexInputAttributes input, TerrainRecord record) {
    const float4 inputPosition = float4(input.position);
    const float subsectionVerts = record.subsectionSize.x;
    // 그리는 LOD와 그 LOD의 subsection 칸 수다(UE GetLodValues — :63–75).
    const uint drawLod = uint(floor(TerrainSectionLod(record, int2(record.grid.yz))));
    const float lodQuads = float((uint(subsectionVerts) >> drawLod) - 1u);
    const float2 xy = inputPosition.xy / lodQuads;
    const float lodCalculated = TerrainCalcLod(record, xy, inputPosition.zw);
    const float lodValue = floor(lodCalculated);
    const float morphAlpha = lodCalculated - lodValue;

    // 섞은 LOD 격자 좌표와 다음 LOD 격자 좌표(LOD 0 칸 단위)다.
    const float2 actualLodCoords = floor(inputPosition.xy * exp2(-(lodValue - float(drawLod))));
    const float invLodScale = exp2(-lodValue);
    const float2 coordTranslate =
        float2(subsectionVerts * invLodScale - 1.0, max(subsectionVerts * 0.5 * invLodScale, 2.0) - 1.0) *
        record.subsectionSize.y;
    const float2 positionLod = actualLodCoords / coordTranslate.x;
    const float2 nextLodCoords = floor(actualLodCoords * 0.5);
    const float2 positionNextLod = nextLodCoords / coordTranslate.y;

    // heightmap texel 중심 UV(+0.5 texel)와 subsection 이동이다.
    const float2 scale = record.heightmapScaleBias.xy;
    const float2 bias = record.heightmapScaleBias.zw + 0.5 * scale + inputPosition.zw * record.subsectionOffset.xy;
    const float mipBias = record.lod.z;
    const float4 sampled = TerrainHeightmap.SampleLevel(TerrainHeightmapSampler, positionLod * scale + bias,
                                                        lodValue - mipBias);
    const float4 sampledNext = TerrainHeightmap.SampleLevel(TerrainHeightmapSampler, positionNextLod * scale + bias,
                                                            lodValue + 1.0 - mipBias);

    TerrainVertex vertex;
    vertex.lodPosition = lerp(float3(positionLod, TerrainDecodeHeight(sampled.xy)),
                              float3(positionNextLod, TerrainDecodeHeight(sampledNext.xy)), morphAlpha);
    vertex.localPosition = vertex.lodPosition + float3(inputPosition.zw * record.subsectionOffset.w, 0.0);
    vertex.normal = TerrainDecodeNormal(lerp(sampled.zw, sampledNext.zw, morphAlpha));
    vertex.subsection = inputPosition.zw;
    return vertex;
}

// local 위치(cm 아님 — component 칸·높이 단위, local → world 변환이 scale을 갖는다)다.
float3 GetVertexInputLocalPosition(VertexInputAttributes input, GpuSceneInstance instance) {
    return ComputeTerrainVertex(input, LoadTerrainRecord()).localPosition;
}

// 이전 프레임 local 위치다(지형은 정적 — 현재와 같다, 45.2.4).
float3 GetVertexInputPreviousLocalPosition(VertexInputAttributes input, GpuSceneInstance instance) {
    return GetVertexInputLocalPosition(input, instance);
}

// 지형 UV다(UE GetLandscapeTexCoords — :365–379).
struct TerrainTexCoords {
    // layer 좌표(local xy + layer UV 이동 + subsection 칸)다.
    float2 layer;
    float2 weightmap;
    float2 heightmap;
};

TerrainTexCoords ComputeTerrainTexCoords(TerrainVertex vertex, TerrainRecord record) {
    const float2 local = vertex.lodPosition.xy;
    TerrainTexCoords coords;
    coords.layer = local + record.subsectionSize.zw + vertex.subsection * record.subsectionOffset.w;
    coords.weightmap = local * record.weightmapScaleBias.xy + record.weightmapScaleBias.zw +
                       vertex.subsection * float2(record.subsectionOffset.z, record.grid.w);
    coords.heightmap = local * record.heightmapScaleBias.xy + record.heightmapScaleBias.zw +
                       0.5 * record.heightmapScaleBias.xy + vertex.subsection * record.subsectionOffset.xy;
    return coords;
}

// local 법선의 tangent 기저 행 [T, B, N]이다(UE CalcTangentBasisFromWorldNormal — :381–389).
float3x3 TerrainTangentBasis(float3 normal) {
    const float3 tangentX = normalize(float3(normal.z, 0.0, -normal.x));
    const float3 tangentY = cross(normal, tangentX);
    return float3x3(tangentX, tangentY, normal);
}

// tangent 기저를 world로 바꾼다(UE TangentToLocal × LocalToWorldNoScaling — :515·:559).
float3x3 TerrainTangentToWorld(float3 normal, GpuSceneInstance instance) {
    return mul(TerrainTangentBasis(normal), GpuSceneLocalToWorldNoScale(GpuSceneLocalToWorldLinear(instance)));
}
