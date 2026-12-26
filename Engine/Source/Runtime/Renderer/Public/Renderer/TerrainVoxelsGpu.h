#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TerrainVoxelDraw.h>

// VoxelConeTracing 지형 voxel화 pass다(Docs/Design/Renderer 45.2.12절 TNR1d3c — 셰이더
// /Engine/Private/VoxelConeTracing/VoxelizeTerrain.rsf). 메시 voxel화(VoxelConeTracingGpu.h)와 같은
// brick atlas에 쓴다.
namespace rocks::render {

// 열린 지형 voxel화 CS다.
struct VoxelizeTerrainShaders {
    uint32 entry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> resources;
};

// 엔진 집합에서 지형 voxel화 CS를 연다. 실패: 셰이더가 없음(옛 쿠킹) NotFound — 로그 없음, 자원
// 지도를 만들 수 없음 — Log Error와 그 오류.
ROCKS_RENDERER_API Result<void> OpenVoxelizeTerrain(Allocator& allocator, ShaderSet& shaders,
                                                    VoxelizeTerrainShaders& out) noexcept;

// 지형 조각마다 dispatch 하나로 opacity를 쓰는 pass 하나를 넣는다. 조각의 brick은 같은 그래프의 앞
// pass가 지웠어야 한다(AddVoxelClearBricksPass). bindFailures는 pass 실행까지 살아 있는 묶기 실패
// 수다(실패한 조각은 건너뛰고 Error 한 번). 오류: 열리지 않음·빈 목록·null heightmap
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddVoxelizeTerrainPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const VoxelizeTerrainShaders& opened, GraphTexture atlas,
                       Span<const TerrainVoxelDraw> draws, uint32* bindFailures) noexcept;

} // namespace rocks::render
