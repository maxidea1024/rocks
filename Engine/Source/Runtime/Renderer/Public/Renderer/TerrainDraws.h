#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TerrainDrawItem.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderTerrainTable;

// 그림자 캐시 서명에서 지형 caster 행에 켜는 bit다(Docs/Design/Renderer 45.2.9절 TNR1b3 — 캐시는
// 서명을 같음으로만 비교하고 행 번호로 장면을 색인하지 않는다. 메시 행 번호와 겹치지 않게 한다).
inline constexpr uint32 TerrainShadowCasterRowBit = 0x8000'0000u;

// 지형 caster의 그림자 캐시 shapeFrame이다(45.2.9절 — (행 값 revision << 40) | (heightmap 내용
// revision << 8) | 그리는 LOD). 같은 LOD 안의 morph 변화는 다시 그리지 않는다.
ROCKS_RENDERER_API uint64 TerrainShadowShapeFrame(uint64 revision, uint32 heightmapRevision,
                                                  uint32 lod) noexcept;

// view 하나의 지형 그리기 항목을 out 끝에 붙인다(45.2.9절 TNR1b3). visibleRows는
// ComputeVisibleTerrain 결과, lodBlock은 그 view의 LOD 블록(table.LodCellCount() 칸)이다.
// wireframe이면 Wireframe 항목만(메시 WireframeItem과 같은 판정), 아니면 행마다 depth
// 항목(머티리얼이 DepthPassVertexNeeded면 MaterialDepth, 아니면 머티리얼 없는 PositionDepth) 하나와
// BasePass 항목 하나다. velocity는 없다. 머티리얼이 Wait인 행은 빼고 센다(capture view 다시 찍기).
// 반환: Wait로 뺀 행 수. 오류: 할당 실패.
//
// 사용 예:
//   auto waiting = AppendTerrainViewDraws(scene.Terrains(), materials, visible.View(),
//                                         block.View(), view.wireframe, result.terrainDraws);
ROCKS_RENDERER_API Result<uint32> AppendTerrainViewDraws(const RenderTerrainTable& table,
                                                         const RenderMaterialTable& materials,
                                                         Span<const uint32> visibleRows,
                                                         Span<const float> lodBlock, bool wireframe,
                                                         Array<TerrainDrawItem>& out) noexcept;

// 그림자 view 하나의 지형 caster 항목을 out 끝에 붙인다(45.2.9절). caster는 살아 있고 GPU 행·LOD
// 칸이 있고 castShadow이며 ShadowCasterOverlaps(setup, bounds.origin, bounds.sphereRadius)인
// 행이다(숨은 행도 — 메시처럼 visibleInMainPass를 보지 않는다). 항목은 ShadowDepthMaterialNeeded면
// ShadowMaterial, 아니면 머티리얼 없는 ShadowDepth다. lodBlock은 그 그림자 view의 주 view 블록이다.
// split이면 그린 caster마다 ShadowStaticCaster{TerrainShadowCasterRowBit | 행, shapeFrame,
// 고른 머티리얼의 shadowRevision}을
// staticCasters 끝에 붙인다(Wait로 뺀 행은 붙이지 않는다 — 준비되면 서명이 바뀌어 다시 그린다).
// terrain.allow_shadows·VoxelSun 거르기는 부르는 쪽 몫이다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
AppendTerrainShadowDraws(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                         const ShadowViewSetup& setup, Span<const float> lodBlock, bool split,
                         Array<TerrainDrawItem>& out,
                         Array<ShadowStaticCaster>& staticCasters) noexcept;

} // namespace rocks::render
