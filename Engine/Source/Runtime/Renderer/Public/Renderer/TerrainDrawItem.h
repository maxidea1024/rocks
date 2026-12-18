#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <RenderData/RenderIds.h>
#include <Renderer/DrawItemKey.h>

namespace rocks::render {

// 지형 그리기 하나다(Docs/Design/Renderer 45.2.9절 TNR1b3). 지형 component(테이블 행) 하나를 한
// LOD로 한 pass에 직접 그린다(instance 1 — instance 목록을 쓰지 않는다). GPU 기록(TNR1b3b)이 레코드
// 시작·LOD 블록 시작·LOD index 범위로 그리기를 만든다.
//
// 사용 예:
//   for (const TerrainDrawItem& item : result.terrainDraws) {
//       Record(item.pass, frame.recordOfRow[item.row], item.lod, item.material, item.cull);
//   }
struct TerrainDrawItem {
    // RenderTerrainTable 행이다.
    uint32 row = 0;
    // 그리는 LOD(floor(min(칸 값, lastLodIndex)) — TerrainDrawLod)다.
    uint32 lod = 0;
    // 머티리얼을 묶는 pass(MaterialDepth·BasePass·ShadowMaterial·머티리얼 Wireframe)의
    // 머티리얼이다(대체면 엔진 기본). 위치 전용 pass는 null이다.
    RenderMaterialId material;
    // PositionDepth·MaterialDepth·BasePass·ShadowDepth·ShadowMaterial·Wireframe 가운데 하나다.
    MeshPass pass = MeshPass::BasePass;
    // 양면 머티리얼이면 None, local → world 행렬식이 음수면 Front, 아니면 Back이다(위치 전용
    // Wireframe은 None — 메시와 같다).
    graphics::CullMode cull = graphics::CullMode::Back;
};

} // namespace rocks::render
