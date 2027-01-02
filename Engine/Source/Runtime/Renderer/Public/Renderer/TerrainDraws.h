#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TerrainBatchSource.h>
#include <Renderer/TerrainDrawItem.h>
#include <Renderer/TerrainMaterialPick.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderTerrainTable;
class TerrainPolyteChoice;

// 그림자 캐시 서명에서 지형 caster 행에 켜는 bit다(Docs/Design/Renderer 45.2.9절 TNR1b3 — 캐시는
// 서명을 같음으로만 비교하고 행 번호로 장면을 색인하지 않는다. 메시 행 번호와 겹치지 않게 한다).
inline constexpr uint32 TerrainShadowCasterRowBit = 0x8000'0000u;

// 지형 caster의 그림자 캐시 shapeFrame이다(45.2.9절 — (행 값 revision << 40) | (heightmap 내용
// revision << 8) | 그리는 LOD). 같은 LOD 안의 morph 변화는 다시 그리지 않는다.
ROCKS_RENDERER_API uint64 TerrainShadowShapeFrame(uint64 revision, uint32 heightmapRevision,
                                                  uint32 lod) noexcept;

// view가 지형을 그리는 방식이다. Surface는 머티리얼 표면이고, 나머지는 보기 모드 pass 하나로
// 그린다(42.5c절 RN6c, Ignis 14.19.3절).
enum class TerrainViewDrawMode : uint8 {
    Surface = 0,
    Wireframe = 1,
    LightmapDensity = 2
};

// view 하나의 지형 그리기 항목을 만든다(45.2.9절 TNR1b3·45.2.12절 TNR1d2). visibleRows는
// ComputeVisibleTerrain 결과, lodBlock은 그 view의 LOD 블록(table.LodCellCount() 칸)이다. 행의
// 머티리얼에 따라 두 목록의 끝에 붙인다.
//
// - out(지형만 이어 그리는 항목): 불투명·마스크는 depth 항목(DepthPassVertexNeeded면 MaterialDepth,
//   아니면 머티리얼 없는 PositionDepth)과 BasePass 항목이다. Wireframe이면 Volume이 아닌 모든 행의
//   Wireframe 항목이다(메시 WireframeItem과 같은 판정). LightmapDensity면 불투명·마스크 행의
//   LightmapDensity 항목이고 머티리얼은 마스크나 WPO가 있을 때만 넣는다.
// - batched(메시 묶음과 섞는 항목 — TerrainBatchSource): 투명은 Translucent(굴절이면 Distortion도),
//   물은 SingleLayerWater, Volume 영역은 VolumetricFogVoxelize다. Surface에만 있다.
//
// velocity는 없다. 머티리얼이 Wait인 행은 빼고 센다(capture view 다시 찍기). editorView이고
// Surface면 편집 표시의 바탕 머티리얼(RenderTerrainEditorDisplays::ChooseBase)이 행의
// 머티리얼을 대신한다.
// 반환: Wait로 뺀 행 수. 오류: 할당 실패.
//
// 사용 예:
//   auto waiting = AppendTerrainViewDraws(scene.Terrains(), materials, visible.View(),
//                                         block.View(), TerrainViewDrawMode::Surface,
//                                         result.terrainDraws, result.terrainBatchDraws);
ROCKS_RENDERER_API Result<uint32>
AppendTerrainViewDraws(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                       Span<const uint32> visibleRows, Span<const float> lodBlock,
                       TerrainViewDrawMode mode, Array<TerrainDrawItem>& out,
                       Array<TerrainDrawItem>& batched, bool editorView = false) noexcept;

// view 하나의 지형 편집 덧그리기 항목을 batched 끝에 붙인다(45.2.14절 TNR5). editor view에서만
// AppendTerrainViewDraws 다음에 부른다. 행마다 표시 목록 순서로 Translucent 항목을 하나씩 만든다.
// AppendTranslucentBatches가 한 행의 항목 순서를 지키므로 뒤 항목이 위에 보인다. 행의 원래
// 머티리얼이 무엇이든(기다리는 중이나 Volume이라도) 그린다. visibleRows와 lodBlock은
// AppendTerrainViewDraws와 같다. 반환: wireframeFill이 거짓이라 뺀 wireframe 항목 수. 오류: 할당
// 실패.
//
// 사용 예:
//   auto skipped = AppendTerrainOverlayDraws(scene.Terrains(), materials, visible.View(),
//                                            block.View(), wireframeFill,
//                                            result.terrainBatchDraws);
ROCKS_RENDERER_API Result<uint32>
AppendTerrainOverlayDraws(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                          Span<const uint32> visibleRows, Span<const float> lodBlock,
                          bool wireframeFill, Array<TerrainDrawItem>& batched) noexcept;

// 행의 원래 머티리얼이 투명이면 Translucent 항목을 out에 쓰고 참을 준다(반투명 그림자 — 52.12절
// TLV6c2). lodValue는 view의 LOD 블록에서 그 행의 칸 값이다. 편집 표시는 그림자를 바꾸지 않으므로
// 보지 않는다. 머티리얼을 기다리거나 투명이 아니면(Volume 포함) 거짓이고 out은 그대로다.
//
// 사용 예:
//   TerrainDrawItem item;
//   if (FindTerrainTranslucentItem(terrains, materials, row, lods[terrains.LodCell(row)], item)) {
//       Draw(item);
//   }
ROCKS_RENDERER_API bool FindTerrainTranslucentItem(const RenderTerrainTable& table,
                                                   const RenderMaterialTable& materials, uint32 row,
                                                   float lodValue, TerrainDrawItem& out) noexcept;

// 행을 Radia 카드에 찍는 항목이다(37.5s절 RDD163 — 가장 고운 LOD, 화면과 같은 머티리얼). 카드에는
// 불투명과 마스크만 남으므로 투명, 물, Volume 머티리얼은 Skip이다. out은 Draw일 때만 쓴다. 편집
// 표시는 보지 않는다.
//
// 사용 예:
//   TerrainDrawItem item;
//   if (ChooseTerrainCardItem(terrains, materials, row, item) == TerrainMaterialOutcome::Draw) {
//       Draw(item);
//   }
ROCKS_RENDERER_API TerrainMaterialOutcome
ChooseTerrainCardItem(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                      uint32 row, TerrainDrawItem& out) noexcept;

// 보이는 행의 편집 표시(바탕과 덧그리기) 가운데 머티리얼을 기다려 아직 그리지 못하는 수다. 화면을
// 남기는 쪽이 표시가 다 보이는지 알 때 쓴다. visibleRows와 lodBlock은 AppendTerrainViewDraws와
// 같다. 할당하지 않는다.
//
// 사용 예:
//   const uint32 waiting = CountWaitingTerrainDisplays(scene.Terrains(), materials,
//                                                      visible.View(), block.View());
ROCKS_RENDERER_API uint32 CountWaitingTerrainDisplays(const RenderTerrainTable& table,
                                                      const RenderMaterialTable& materials,
                                                      Span<const uint32> visibleRows,
                                                      Span<const float> lodBlock) noexcept;

// Volume 영역 지형의 볼륨 안개 voxel화 묶음을 붙인다(45.2.12절 TNR1d2). 항목마다 묶음 하나이고
// indices의 값은 GPU Scene 행이다 — voxel화 셰이더는 그 행의 local bounds 상자를 slice마다
// 사각형으로 그리므로 정점 입력이 필요 없다(UE VoxelizeVolumePrimitive도 원래 정점 팩토리를 쓰지
// 않는다). candidates에는 간추리지 않는 항목을 나란히 붙인다. 반환: maxIndices 때문에 건너뛴 묶음
// 수. 오류: 할당 실패.
ROCKS_RENDERER_API Result<uint32> AppendTerrainVolumeBatches(const TerrainBatchSource& terrain,
                                                             usize maxIndices,
                                                             Array<uint32>& indices,
                                                             Array<InstanceBatch>& batches,
                                                             Array<uint32>& candidates) noexcept;

// 지형 편집 묶음의 종류다(49장, 45.2.13절 TNR1e).
enum class TerrainEditorBatchKind : uint8 {
    // hit proxy — 보이는 모든 행. 투명은 view가 허용할 때만이다.
    HitProxy,
    // 선택 깊이 — 편집 선택 표시(TerrainRenderDesc::editorFlags)가 있는 행만, cull 없이. 투명은 늘
    // 넣는다.
    Selection
};

// view 하나의 지형 hit proxy·선택 깊이 묶음을 out 끝에 붙인다(45.2.13절 TNR1e). 묶음은 행마다
// 하나이고 terrainRow·terrainLod·terrainLodBlock만 뜻이 있다(간추리지 않고 직접 그린다 —
// RendererGpu::RecordTerrainDraw). 머티리얼은 화면과 같게 고르며, 기다리는 행과 Volume 영역은
// 화면의 표면이 아니라 뺀다. HitProxyMaterialNeeded면 머티리얼 셰이더, 아니면 머티리얼 없는
// 묶음(엔진 셰이더)이다. visibleRows는 Polyte로 그리는 component도 든 목록이다(집기와 외곽선은 늘
// heightmap으로 그린다 — Terrain 16.6절). lodBlock은 AppendTerrainViewDraws와 같고 lodBlockIndex는
// 그 view의 LOD 블록 번호다. 오류: 할당 실패.
//
// 사용 예:
//   auto added = AppendTerrainEditorBatches(table, materials, result.editorTerrain.View(),
//                                           result.terrainLods.View(), viewIndex,
//                                           TerrainEditorBatchKind::Selection, true,
//                                           result.selectionBatches);
ROCKS_RENDERER_API Result<void>
AppendTerrainEditorBatches(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                           Span<const uint32> visibleRows, Span<const float> lodBlock,
                           uint32 lodBlockIndex, TerrainEditorBatchKind kind, bool allowTranslucent,
                           Array<InstanceBatch>& out) noexcept;

// view 하나에서 custom depth를 켠 지형의 묶음을 out 끝에 붙인다(37.5s절 6). 묶음의 모양과 그리는
// 길은 AppendTerrainEditorBatches와 같고 stencil 값과 쓰는 방식이 더 있다. 가려진 행도 넣는다.
// CustomDepthPassNeeded가 거짓인 머티리얼(Volume 영역, custom depth를 쓰지 않는 투명)은 뺀다.
// 오류: 할당 실패.
//
// 사용 예:
//   auto added = AppendTerrainCustomDepthBatches(table, materials, result.visibleTerrain.View(),
//                                                result.terrainLods.View(), viewIndex,
//                                                result.customDepthBatches);
ROCKS_RENDERER_API Result<void>
AppendTerrainCustomDepthBatches(const RenderTerrainTable& table,
                                const RenderMaterialTable& materials,
                                Span<const uint32> visibleRows, Span<const float> lodBlock,
                                uint32 lodBlockIndex, Array<InstanceBatch>& out) noexcept;

// view 하나의 depth·base 항목을 GPU 간추리기에 넣는다(HZB 가림 — 45.2.12절 TNR1d1). 메시의 네
// 목록을 붙인 바로 뒤에 부른다(view 항목 범위가 이어져야 한다).
//
// - 후보: visibleTerrain의 행마다 하나를 cullRows에 넣는다(GPU Scene 행, base 머티리얼이 WPO를 쓰면
//   InstanceCullAlwaysVisibleBit도). 후보 번호는 firstCandidate(그 view 메시 후보 수) + 목록 안
//   번호다.
// - 항목: draws의 항목마다 indices(GPU Scene 행)와 candidates(후보 번호 | 간추리기 묶음 — depth는
//   DepthGroup, base는 FinalGroup)에 하나를 붙이고 그 자리를 listEntry에 적는다.
// - indices가 maxIndices를 넘으면 그 행의 항목을 모두 draws에서 뺀다(depth와 base 하나만 남으면
//   깊이만 있거나 깊이 없이 그려진다).
//
// draws는 AppendTerrainViewDraws(visibleTerrain, Surface) 결과여야 한다. cullRows는
// 비우고 채운다. 반환: 뺀 항목 수. 오류: 할당 실패.
//
// 사용 예:
//   auto skipped = AppendTerrainCullEntries(table, materials, result.visibleTerrain.View(),
//                                           static_cast<uint32>(result.visibleRows.Size()), limit,
//                                           result.terrainDraws, indices, candidates,
//                                           result.terrainCullRows);
ROCKS_RENDERER_API Result<uint32>
AppendTerrainCullEntries(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                         Span<const uint32> visibleTerrain, uint32 firstCandidate,
                         uint32 maxIndices, Array<TerrainDrawItem>& draws, Array<uint32>& indices,
                         Array<uint32>& candidates, Array<uint32>& cullRows) noexcept;

// 지형 행이 그림자를 드리울 수 있는가다: 살아 있고 GPU 행과 LOD 칸이 있고 castShadow이며, polyte의
// 메시가 대신 드리우지 않는다. polyte가 null이면 메시가 대신하지 않는 것으로 본다. 머티리얼은 보지
// 않는다(ChooseTerrainShadowItem).
ROCKS_RENDERER_API bool TerrainRowCastsShadow(const RenderTerrainTable& table, uint32 row,
                                              const TerrainPolyteChoice* polyte) noexcept;

// 그림자를 드리우는 지형 행(TerrainRowCastsShadow)의 그리기 항목을 고른다. 그림자 atlas와 가상
// 그림자가 함께 쓴다. lodValue는 그림자를 보는 화면의 LOD 블록에서 그 행의 칸 값이다. 투명과 Volume
// 머티리얼이거나 머티리얼을 기다리면 거짓이고 out은 그대로다. shadowRevision이 있으면 고른
// 머티리얼의 RenderMaterial::shadowRevision을 적는다.
//
// 사용 예:
//   TerrainDrawItem item;
//   if (TerrainRowCastsShadow(table, row, &polyte) &&
//       ChooseTerrainShadowItem(table, materials, row, lods[table.LodCell(row)], item)) {
//       Draw(item);
//   }
ROCKS_RENDERER_API bool ChooseTerrainShadowItem(const RenderTerrainTable& table,
                                                const RenderMaterialTable& materials, uint32 row,
                                                float lodValue, TerrainDrawItem& out,
                                                uint64* shadowRevision = nullptr) noexcept;

// 그려 둔 지형 그림자의 머티리얼이 그대로인지 견주는 번호다. item과 shadowRevision은
// ChooseTerrainShadowItem이 준 것이다. 깊이가 머티리얼을 읽고 행에 custom primitive data가 있으면
// 그 값도 섞고(Docs/Design/Renderer 58.6절), 아니면 shadowRevision 그대로다.
ROCKS_RENDERER_API uint64 TerrainShadowMaterialRevision(const RenderTerrainTable& table,
                                                        const TerrainDrawItem& item,
                                                        uint64 shadowRevision) noexcept;

// 그림자 view 하나의 지형 caster 항목을 out 끝에 붙인다(45.2.9절). caster는 살아 있고 GPU 행·LOD
// 칸이 있고 castShadow이며 ShadowCasterOverlaps(setup, bounds.origin, bounds.sphereRadius)인
// 행이다(숨은 행도 — 메시처럼 visibleInMainPass를 보지 않는다). 투명·Volume 머티리얼은 빠지고 물은
// 들어간다. 항목은 ShadowDepthMaterialNeeded면
// ShadowMaterial, 아니면 머티리얼 없는 ShadowDepth다. lodBlock은 그 그림자 view의 주 view 블록이다.
// split이면 그린 caster마다 ShadowStaticCaster{TerrainShadowCasterRowBit | 행, shapeFrame,
// TerrainShadowMaterialRevision}을
// staticCasters 끝에 붙인다(Wait로 뺀 행은 붙이지 않는다 — 준비되면 서명이 바뀌어 다시 그린다).
// polyte를 주면 메시가 대신 드리우는 행을 뺀다(지형 16.6절). null이면 모두 heightmap이다.
// terrain.allow_shadows·VoxelSun 거르기는 부르는 쪽 몫이다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
AppendTerrainShadowDraws(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                         const ShadowViewSetup& setup, Span<const float> lodBlock, bool split,
                         Array<TerrainDrawItem>& out, Array<ShadowStaticCaster>& staticCasters,
                         const TerrainPolyteChoice* polyte = nullptr) noexcept;

} // namespace rocks::render
