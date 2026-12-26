#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/TerrainVoxelPatch.h>
#include <Renderer/VoxelConeTracing.h>

// VoxelConeTracing이 지형을 voxel로 만들 때 쓰는 계산이다(Docs/Design/Renderer 45.2.12절
// TNR1d3b·d3c).
// UE에는 대응이 없다(UE는 Lumen heightfield). 모두 GPU 없이 도는 순수 함수다.
namespace rocks::render {

class RenderTerrainTable;

// voxel 한 변에 맞는 지형 LOD다: 칸 한 변 × 2^LOD ≤ voxel 한 변인 가장 큰 LOD(0 이상 lastLod 이하).
// 변환 반올림만큼의 차이는 같은 크기로 본다.
// quadSize가 양수가 아니면 lastLod다.
ROCKS_RENDERER_API uint32 TerrainVoxelLod(double voxelSize, double quadSize,
                                          uint32 lastLod) noexcept;

// voxel 단계마다의 LOD 블록을 만든다. out은 단계 순으로 이은 블록(각 table.LodCellCount() 칸)이고
// 빈 칸은 TerrainMissingLod다. 한 단계 안에서 한 LOD 그룹의 칸은 모두 같은 정수다: 칸 한 변은 그룹
// 첫 행 변환의 x·y scale 가운데 작은 값, 마지막 LOD는 그룹 안 최솟값이다. component 강제 LOD와
// 카메라는 보지 않는다. scratch는 그룹마다의 임시 값을 할당한다. 오류: 할당 실패(out은 비었다).
ROCKS_RENDERER_API Result<void> FillTerrainVoxelLods(const RenderTerrainTable& table,
                                                     const VoxelConeTracingSettings& settings,
                                                     Allocator& scratch,
                                                     Array<float>& out) noexcept;

// component를 lod로 그린 표면을 모두 담는 world 상자들을 out 뒤에 붙인다. 높이 묶음마다(LOD ≥ 4는
// 2^lod 칸을 한 상자로) 하나이고, 거친 LOD가 읽는 이웃 texel까지의 높이 범위를 쓴다. heightBlocks가
// 비었으면 desc.bounds 상자 하나다. 오류: 할당 실패(앞부분만 붙었을 수 있다).
//
// 사용 예:
//   bounds.Clear();
//   if (auto made = AppendTerrainVoxelBounds(desc, lod, bounds); made) {
//       MarkTerrainVoxelPages(settings, level, origin, bounds.View(), levelPages);
//   }
ROCKS_RENDERER_API Result<void> AppendTerrainVoxelBounds(const TerrainRenderDesc& desc, uint32 lod,
                                                         Array<VoxelBounds>& out) noexcept;

// 상자가 지나는 창 안 페이지를 1로 둔다. levelPages는 단계 하나의 P³ byte(자리는
// VoxelClipmap::Update의 windowPages와 같다)이고 windowOrigin은 그 단계 창의 최소 페이지다. 크기가
// P³이 아니면 아무것도 쓰지 않는다.
ROCKS_RENDERER_API void MarkTerrainVoxelPages(const VoxelConeTracingSettings& settings,
                                              uint32 level, const IntVec3& windowOrigin,
                                              Span<const VoxelBounds> bounds,
                                              Span<uint8> levelPages) noexcept;

// component를 lod로 voxel화할 때 단계 level의 페이지 page와 xy가 겹치는 조각(subsection마다 최대
// 하나)을 out 뒤에 붙인다. 높이는 보지 않는다(페이지 밖 칸은 GPU가 버린다). brickOrigin은 그
// 페이지 brick의 atlas 원점(VoxelBrickOrigin)이다. localToWorld의 역행렬이 없으면(scale 0) 칸
// 전체를 넣는다. 오류: 할당 실패(앞부분만 붙었을 수 있다).
//
// 사용 예(갱신 페이지마다 겹친 행에서):
//   const uint32 lod = rows[row].lods[update.level];
//   const IntVec3 origin = VoxelBrickOrigin(settings, update.brick);
//   AppendTerrainVoxelPatches(table.Desc(row), lod, settings, update.level, update.page, origin,
//                             patches);
ROCKS_RENDERER_API Result<void> AppendTerrainVoxelPatches(const TerrainRenderDesc& desc, uint32 lod,
                                                          const VoxelConeTracingSettings& settings,
                                                          uint32 level, const IntVec3& page,
                                                          const IntVec3& brickOrigin,
                                                          Array<TerrainVoxelPatch>& out) noexcept;

} // namespace rocks::render
