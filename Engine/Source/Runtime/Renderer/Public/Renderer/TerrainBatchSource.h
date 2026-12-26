#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Renderer/TerrainDrawItem.h>

namespace rocks::render {

class RenderTerrainTable;

// 메시 묶음과 한 목록에 섞을 view 하나의 지형 항목이다(Docs/Design/Renderer 45.2.12절 TNR1d2 —
// AppendTranslucentBatches·AppendTerrainVolumeBatches). table이 null이면 지형이 없다.
//
// 사용 예:
//   const TerrainBatchSource terrain{&scene.Terrains(), result.terrainBatchDraws.View(),
//   viewIndex}; auto skipped = AppendTranslucentBatches(scene, gpuScene, rows,
//   MeshPass::Translucent, camera,
//                                           limit, scratch, indices, batches, &candidates,
//                                           terrain);
struct TerrainBatchSource {
    const RenderTerrainTable* table = nullptr;
    // AppendTerrainViewDraws의 batched 목록이다. 다른 pass의 항목이 섞여 있어도 된다(pass로
    // 거른다).
    Span<const TerrainDrawItem> items;
    // 그 view의 LOD 블록 번호다(TerrainFrame — view 결과 번호).
    uint32 lodBlock = 0;
};

} // namespace rocks::render
