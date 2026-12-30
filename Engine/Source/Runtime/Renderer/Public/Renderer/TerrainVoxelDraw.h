#pragma once

#include <RenderGraph/RenderGraph.h>
#include <Renderer/TerrainVoxelPatch.h>

namespace rocks::render {

// 이번 그래프에서 voxel화할 지형 조각과 그 heightmap(그래프에 import한 텍스처)이다
// (Docs/Design/Renderer 45.2.12절 TNR1d3c — AddVoxelizeTerrainPass의 입력).
struct TerrainVoxelDraw {
    TerrainVoxelPatch patch;
    GraphTexture heightmap;
};

} // namespace rocks::render
