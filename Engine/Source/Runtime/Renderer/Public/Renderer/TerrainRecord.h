#pragma once

#include <Base/Types.h>
#include <RenderData/RenderTerrainDesc.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

struct TerrainLodGroup;

// 지형 레코드 하나(float4 TerrainRecordFloat4Count개 — 배치는 Shaders/Shared/TerrainRecordLayout.h,
// Docs/Design/Renderer 45.2.7절 TNR1b1)를 채운다. 그리는 component마다 장면 자원 terrainData에 두고
// 정점 입력 Terrain이 읽는다(UE FLandscapeUniformShaderParameters·LandscapeContinuousLODParameters
// 값). heightmap 크기는 desc.heightmapSize(0 이하는 UE처럼 1로 본다 — 45.2.9절), gpuRow는 그
// component의 GPU Scene 바깥 행이다(bit 그대로 싣는다). desc는 RenderTerrainTable::ValidateDesc를
// 통과한 값이다.
//
// 사용 예:
//   shader::ShaderFloat4 record[TerrainRecordFloat4Count];
//   PackTerrainRecord(table.Desc(row), table.LodGroups()[table.LodGroupOf(row)],
//                     table.GpuRow(row), record);
ROCKS_RENDERER_API void PackTerrainRecord(const TerrainRenderDesc& desc,
                                          const TerrainLodGroup& group, uint32 gpuRow,
                                          shader::ShaderFloat4* out) noexcept;

} // namespace rocks::render
