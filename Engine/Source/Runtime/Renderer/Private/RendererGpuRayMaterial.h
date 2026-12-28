#pragma once

#include <Renderer/RendererGpu.h>

#include "RayMeshSources.h"

namespace rocks::render {

// 지형을 읽는 dispatch들이 한 그래프에서 함께 쓰는 것이다. fallback은 실패한 heightmap 대신 묶는
// 텍스처를 갖는다.
//
// 사용 예:
//   const RayTerrainInputs inputs{scene.Terrains(), sources_, imported, textures, terrainFrame_};
//   RayTerrainDraw draw;
//   auto planned = gpu_.PlanRayTerrain(frame, inputs, row, geometry, draw);
struct RendererGpu::RayTerrainInputs {
    const RenderTerrainTable& table;
    RayMeshSources& sources;
    Array<ImportedBuffer>& imported;
    Array<ImportedTexture>& importedTextures;
    TerrainDrawFrame& fallback;
};

// 지형 component 하나를 읽는 dispatch의 값이다.
struct RendererGpu::RayTerrainDraw {
    // RayMeshSources의 번호다.
    uint32 source = 0;
    // MeshDraw의 정점 입력 레코드와 LOD 블록의 시작이다.
    uint32 inputRecord = 0;
    uint32 lodBlock = 0;
    GraphTexture heightmap;
};

} // namespace rocks::render
