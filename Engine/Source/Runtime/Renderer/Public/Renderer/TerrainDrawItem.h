#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <RenderData/RenderIds.h>
#include <Renderer/DrawItemKey.h>

namespace rocks::render {

// 간추리지 않고 직접 그리는 항목의 listEntry 값이다(그림자·Wireframe).
inline constexpr uint32 NoTerrainListEntry = 0xFFFF'FFFFu;

// 지형 행이 아닌 묶음·그림자의 terrainRow 값이다(InstanceBatch·TranslucentShadowSetup).
inline constexpr uint32 NoTerrainRow = 0xFFFF'FFFFu;

// 지형 그리기 하나다(Docs/Design/Renderer 45.2.9절 TNR1b3). 지형 component(테이블 행) 하나를 한
// LOD로 한 pass에 그린다(instance 1 — 셰이더는 instance 목록을 읽지 않는다). GPU 기록(TNR1b3b)이
// 레코드 시작·LOD 블록 시작·LOD index 범위로 그리기를 만든다. listEntry가 있으면 GPU 간추리기가
// 그릴지 정한다(HZB 가림 — 45.2.12절 TNR1d1).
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
    // 머티리얼을 묶는 pass의 머티리얼이다(대체면 엔진 기본). 위치 전용
    // pass(PositionDepth·ShadowDepth·머티리얼 없는 Wireframe·LightmapDensity)는 null이다.
    RenderMaterialId material;
    // PositionDepth·MaterialDepth·BasePass·ShadowDepth·ShadowMaterial·Wireframe·LightmapDensity
    // 가운데 하나이거나 메시 묶음과 섞는
    // pass(Translucent·Distortion·SingleLayerWater·VolumetricFogVoxelize — 45.2.12절 TNR1d2)다.
    MeshPass pass = MeshPass::BasePass;
    // 양면 머티리얼이면 None, local → world 행렬식이 음수면 Front, 아니면 Back이다(위치 전용
    // Wireframe은 None — 메시와 같다).
    graphics::CullMode cull = graphics::CullMode::Back;
    // InstanceIndices 안 이 항목의 자리다(view의 depth·base 항목 — AppendTerrainCullEntries가
    // 정한다). 간접 인자의 instance 수가 이 자리의 간추린 결과(0 또는 1)다.
    uint32 listEntry = NoTerrainListEntry;
    // 삼각형 모서리만 그린다(편집 덧그리기 — 45.2.14절. 장치에 wireframeFill이 있을 때만 만든다).
    bool wireframe = false;
};

} // namespace rocks::render
