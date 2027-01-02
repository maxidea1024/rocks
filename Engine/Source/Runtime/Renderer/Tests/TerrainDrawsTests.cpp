#include "../../../../Shaders/Shared/EditorPickLayout.h"
#include "../../../../Shaders/Shared/GpuSceneLayout.h"
#include "../../../../Shaders/Shared/TerrainRecordLayout.h"
#include "TerrainDrawBench.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceCullLists.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/SceneVisibility.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/TerrainFrame.h>
#include <Renderer/TerrainLod.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <string.h>

// TNR1b3a 시험이다(Docs/Design/Renderer 45.2.9절): 머티리얼 고르기(own·null·대기·기본 없음·구멍·
// Volume·투명·Terrain 셰이더 없음·로그 한 번), heightmap 크기 검사·행 값 revision, LOD 블록(행
// 범위·나눔 같은 결과·그리는 LOD 자르기), 가시성(frustum·거리·mainPass 끔·GPU 행 없음), view 그리기
// 항목(pass 판정·cull·Wireframe), 그림자 caster(castShadow·겹침·서명), 프레임 자료 배치(LOD
// 영역·남는 칸 −1· 레코드 시작·GPU 행 bit·typed 상한), view 강제 LOD 검사.
using namespace rocks;

namespace terrain_draws_tests_file {

using namespace rocks::terrain_draw_bench;

// 머티리얼 고르기: own은 그대로, null은 엔진 기본(없으면 Skip — Error 한 번), Volume·투명은
// 그대로(45.2.12절 TNR1d2), Terrain 셰이더가 없는 머티리얼은 엔진 기본(Warning 한 번), 텍스처
// Pending은 Wait(Info 한 번 — 선택이 바뀔 때만).
TEST(Renderer_TerrainMaterialChoice) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId nullMaterials[2] = {RenderMaterialId{}, renderer_test::DrawMaterialId};
    const uint8 lods[MaxLod + 1] = {1, 0, 0, 0, 0, 0};
    const RenderMaterialId volumeMaterials[1] = {VolumeMaterialId};
    const RenderMaterialId translucentMaterials[1] = {TranslucentMaterialId};
    const RenderMaterialId texturedMaterials[1] = {TextureMaterialId};
    const RenderMaterialId maskedMaterials[1] = {MaskedMaterialId};
    TerrainRenderDesc own = TerrainAt(0.0);
    TerrainRenderDesc mixed = TerrainAt(200.0);
    mixed.materials = nullMaterials;
    mixed.lodToMaterial = lods;
    TerrainRenderDesc masked = TerrainAt(400.0);
    masked.materials = maskedMaterials;
    TerrainRenderDesc volumeA = TerrainAt(600.0);
    volumeA.materials = volumeMaterials;
    TerrainRenderDesc volumeB = TerrainAt(800.0);
    volumeB.materials = volumeMaterials;
    TerrainRenderDesc translucent = TerrainAt(1000.0);
    translucent.materials = translucentMaterials;
    TerrainRenderDesc textured = TerrainAt(1200.0);
    textured.materials = texturedMaterials;
    const RenderTerrainAdd adds[] = {{Terrain(0), own},     {Terrain(1), mixed},
                                     {Terrain(2), masked},  {Terrain(3), volumeA},
                                     {Terrain(4), volumeB}, {Terrain(5), translucent},
                                     {Terrain(6), textured}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.table.LiveCount() == 7);

    TerrainMaterialPick pick = bench.Pick(0);
    CHECK(pick.outcome == TerrainMaterialOutcome::Draw &&
          pick.id == renderer_test::DrawMaterialId && pick.material != nullptr);
    // LOD 1은 목록 0(null)이다: 엔진 기본이 없으면 Skip이고 Error는 바뀔 때 한 번이다.
    CHECK(bench.Pick(1, 1).outcome == TerrainMaterialOutcome::Skip);
    CHECK(bench.Pick(1, 1).outcome == TerrainMaterialOutcome::Skip);
    CHECK(logs.Count(LogLevel::Error, MissingDefaultTemplate) == 1);
    // LOD 0은 목록 1(Draw)이다.
    CHECK(bench.Pick(1, 0).id == renderer_test::DrawMaterialId);
    REQUIRE(bench.materials.table.SetEngineDefault(TwoSidedMaterialId));
    pick = bench.Pick(1, 1);
    CHECK(pick.outcome == TerrainMaterialOutcome::Draw && pick.id == TwoSidedMaterialId);
    // 마스크 머티리얼(구멍)도 LOD 목록에서 고른다.
    CHECK(bench.Pick(2, 3).id == MaskedMaterialId);
    // Volume과 투명은 거부하지 않는다(어느 pass에 그릴지는 항목 만들기가 나눈다).
    CHECK(bench.Pick(3).outcome == TerrainMaterialOutcome::Draw &&
          bench.Pick(3).id == VolumeMaterialId && bench.Pick(4).id == VolumeMaterialId);
    CHECK(bench.Pick(5).outcome == TerrainMaterialOutcome::Draw &&
          bench.Pick(5).id == TranslucentMaterialId);
    CHECK(logs.Count(LogLevel::Error, MissingDefaultTemplate) == 1);
    // 텍스처 Pending → Wait(Info 한 번), Ready → Draw.
    bench.materials.context.texture = render::RenderResourceState::Pending;
    bench.materials.table.SetContext(&bench.materials.context.context);
    CHECK(bench.Pick(6).outcome == TerrainMaterialOutcome::Wait);
    CHECK(bench.Pick(6).outcome == TerrainMaterialOutcome::Wait);
    CHECK(logs.Count(LogLevel::Info, WaitTemplate) == 1);
    // 목록이 같은 값 교체(heightmap 갱신)는 기억을 남긴다 — 로그가 다시 나오지 않는다.
    TerrainRenderDesc resent = textured;
    resent.heightmapRevision = 5;
    const RenderTerrainUpdate sameList[] = {{Terrain(6), resent}};
    SceneChangeList sameChanges;
    sameChanges.terrainUpdates = sameList;
    REQUIRE(bench.Apply(sameChanges));
    CHECK(bench.Pick(6).outcome == TerrainMaterialOutcome::Wait);
    CHECK(logs.Count(LogLevel::Info, WaitTemplate) == 1);
    // 목록이 바뀌면 처음부터 고른다.
    TerrainRenderDesc replaced = resent;
    replaced.materials = maskedMaterials;
    const RenderTerrainUpdate newList[] = {{Terrain(6), replaced}};
    SceneChangeList newChanges;
    newChanges.terrainUpdates = newList;
    REQUIRE(bench.Apply(newChanges));
    CHECK(bench.Pick(6, 1).outcome == TerrainMaterialOutcome::Draw);
    REQUIRE(bench.Apply(sameChanges));
    CHECK(bench.Pick(6).outcome == TerrainMaterialOutcome::Wait);
    CHECK(logs.Count(LogLevel::Info, WaitTemplate) == 2);
    bench.materials.context.texture = render::RenderResourceState::Ready;
    bench.materials.table.SetContext(&bench.materials.context.context);
    CHECK(bench.Pick(6).outcome == TerrainMaterialOutcome::Draw);
}

// 하늘 머티리얼(53.2절 FU2)은 지형 표면이 될 수 없다: 그리지 않고 Error는 한 번이다.
TEST(Renderer_TerrainRejectsSkyMaterial) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions options;
    options.isSky = true;
    const renderer_test::TestMaterial sky(bench.allocator, options);
    const RenderMaterialId skyMaterials[1] = {RenderMaterialId{SlotHandle{21, 1}}};
    REQUIRE((sky.ready && bench.materials.table.Add(skyMaterials[0], sky.Desc())));
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.materials = skyMaterials;
    const RenderTerrainAdd adds[] = {{Terrain(0), desc}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.Pick(0).outcome == TerrainMaterialOutcome::Skip);
    CHECK(bench.Pick(0).outcome == TerrainMaterialOutcome::Skip);
    CHECK(logs.Count(LogLevel::Error, SkyTemplate) == 1);
}

// Terrain 정점 입력 셰이더가 없는 투명 머티리얼은 머티리얼 전체가 엔진 기본(불투명)으로 바뀌어
// depth·base 항목과 그림자를 갖는다. Warning은 한 번이고, 셰이더가 생기면 투명 항목으로 돌아온다.
// 엔진 기본 자신에 없으면 바꾸지 않는다(그리기가 Error를 낸다).
TEST(Renderer_TerrainMaterialWithoutTerrainShaders) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.materials.table.SetEngineDefault(TwoSidedMaterialId));
    const RenderMaterialId blended[1] = {DistortionMaterialId};
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.materials = blended;
    const RenderTerrainAdd adds[] = {{Terrain(0), desc}};
    REQUIRE(bench.Add(adds));
    renderer_test::TestMaterialContext& context = bench.materials.context;
    context.noTerrainBundle = bench.materials.table.Find(DistortionMaterialId)->bundleId;
    REQUIRE(context.noTerrainBundle != 0);
    bench.materials.table.SetContext(&context.context);
    CHECK(!bench.materials.table.Find(DistortionMaterialId)->terrainReady &&
          bench.materials.table.Find(DistortionMaterialId)->verdict ==
              render::RenderMaterialVerdict::Draw);

    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    const uint32 rows[] = {0};
    for (uint32 repeat = 0; repeat < 2; ++repeat) {
        Array<TerrainDrawItem> items(bench.allocator);
        Array<TerrainDrawItem> batched(bench.allocator);
        REQUIRE(render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows,
                                               block.View(), TerrainViewDrawMode::Surface, items,
                                               batched));
        REQUIRE(items.Size() == 2 && batched.IsEmpty());
        CHECK(SameItem(items[0], 0, MeshPass::PositionDepth, {}, graphics::CullMode::None) &&
              SameItem(items[1], 0, MeshPass::BasePass, TwoSidedMaterialId,
                       graphics::CullMode::None));
    }

    CHECK(logs.Count(LogLevel::Warning, DefaultTemplate) == 1);
    Array<TerrainDrawItem> shadows(bench.allocator);
    Array<render::ShadowStaticCaster> casters(bench.allocator);
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, shadows, casters));
    REQUIRE(shadows.Size() == 1 && casters.Size() == 1);
    CHECK(casters[0].materialRevision ==
          bench.materials.table.Find(TwoSidedMaterialId)->shadowRevision);

    // 셰이더가 생겼다.
    const uint64 bundle = context.noTerrainBundle;
    context.noTerrainBundle = 0;
    bench.materials.table.SetContext(&context.context);
    CHECK(bench.Pick(0).id == DistortionMaterialId);

    // 엔진 기본이 자신이면 그대로 고른다.
    context.noTerrainBundle = bundle;
    bench.materials.table.SetContext(&context.context);
    REQUIRE(bench.materials.table.SetEngineDefault(DistortionMaterialId));
    CHECK(bench.Pick(0).outcome == TerrainMaterialOutcome::Draw &&
          bench.Pick(0).id == DistortionMaterialId);
}

// 지형 조합 머티리얼은 Terrain 셰이더만 갖는다. 지형은 그 머티리얼로 그리고 경고하지 않는다.
TEST(Renderer_TerrainDrawsTerrainOnlyMaterial) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.materials.table.SetEngineDefault(TwoSidedMaterialId));
    const RenderMaterialId combination[1] = {DistortionMaterialId};
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.materials = combination;
    const RenderTerrainAdd adds[] = {{Terrain(0), desc}};
    REQUIRE(bench.Add(adds));
    renderer_test::TestMaterialContext& context = bench.materials.context;
    context.terrainOnlyBundle = bench.materials.table.Find(DistortionMaterialId)->bundleId;
    REQUIRE(context.terrainOnlyBundle != 0);
    bench.materials.table.SetContext(&context.context);
    CHECK(!bench.materials.table.Find(DistortionMaterialId)->meshReady);
    CHECK(bench.Pick(0).outcome == TerrainMaterialOutcome::Draw &&
          bench.Pick(0).id == DistortionMaterialId);
    CHECK(logs.Count(LogLevel::Warning, DefaultTemplate) == 0);
}

// heightmap 크기 0은 거부, 행 값 revision은 추가·값 교체마다 테이블 전체 counter에서 새 값이고
// 제거·재추가에도 앞 값으로 돌아가지 않는다.
TEST(Renderer_TerrainTableRevisionAndHeightmapSize) {
    DrawBench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc zero = TerrainAt(0.0);
    zero.heightmapSize = IntVec2(0, 128);
    CHECK(RenderTerrainTable::ValidateDesc(zero) != nullptr);
    zero.heightmapSize = IntVec2(256, -1);
    CHECK(RenderTerrainTable::ValidateDesc(zero) != nullptr);

    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    REQUIRE(bench.Add(adds));
    const uint64 first = bench.table.Revision(0);
    const uint64 second = bench.table.Revision(1);
    CHECK(first != 0 && second != 0 && first != second);
    const RenderTerrainUpdate updates[] = {{Terrain(0), TerrainAt(0.0)}};
    SceneChangeList update;
    update.terrainUpdates = updates;
    REQUIRE(bench.Apply(update));
    const uint64 updated = bench.table.Revision(0);
    CHECK(updated > second);
    const RenderTerrainId removes[] = {Terrain(0)};
    const RenderTerrainAdd readd[] = {{Terrain(0, 2), TerrainAt(0.0)}};
    SceneChangeList again;
    again.terrainRemoves = removes;
    again.terrainAdds = readd;
    REQUIRE(bench.Apply(again));
    CHECK(bench.table.Revision(0) > updated);
}

// LOD 블록: 행 범위는 그 행 칸만 쓰고, 나눔(ParallelFor)과 직렬이 같은 블록을 만들고, 그리는 LOD는
// floor(min(칸, lastLodIndex)) — 음수는 0이다.
TEST(Renderer_TerrainLodRowsAndDrawLod) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                                     {Terrain(1), TerrainAt(2000.0)},
                                     {Terrain(2), TerrainAt(8000.0)}};
    REQUIRE(bench.Add(adds));
    const render::RenderView view = FrontView();
    const uint32 cells = bench.table.LodCellCount();
    REQUIRE(cells >= 3);
    Array<float> serial(bench.allocator);
    Array<float> parallel(bench.allocator);
    Array<float> partial(bench.allocator);
    REQUIRE(serial.TryResize(cells) && parallel.TryResize(cells) && partial.TryResize(cells));
    render::TerrainLodOverrides overrides;
    render::FillTerrainLodBlock(bench.table, view.cameraLocation, view.viewToClipNoJitter,
                                overrides, serial.View());
    REQUIRE(render::FillTerrainLodBlockParallel(bench.table, view.cameraLocation,
                                                view.viewToClipNoJitter, overrides, bench.scheduler,
                                                bench.allocator, parallel.View()));
    for (float& cell : partial) {
        cell = 99.0f;
    }

    render::FillTerrainLodRows(bench.table, view.cameraLocation, view.viewToClipNoJitter, overrides,
                               1, 2, partial.View());
    for (uint32 cell = 0; cell < cells; ++cell) {
        CHECK(serial[cell] == parallel[cell]);
    }

    // 행 1 칸만 바뀌었다.
    for (uint32 row = 0; row < 3; ++row) {
        const uint32 cell = bench.table.LodCell(row);
        CHECK(row == 1 ? partial[cell] == serial[cell] : partial[cell] == 99.0f);
    }

    // 가까운 행이 먼 행보다 LOD가 낮다.
    CHECK(serial[bench.table.LodCell(0)] < serial[bench.table.LodCell(2)]);
    const TerrainRenderDesc& desc = bench.table.Desc(0);
    CHECK(render::TerrainDrawLod(desc, 2.7f) == 2 && render::TerrainDrawLod(desc, 7.5f) == 5 &&
          render::TerrainDrawLod(desc, -1.0f) == 0 && render::TerrainDrawLod(desc, 5.0f) == 5);
}

// 가시성: 앞의 행만 보인다 — 뒤, visibleInMainPass 끔, 최대 그리기 거리 밖, GPU 행 없음(GPU Scene
// 용량 부족)은 빠진다. 결과는 행 오름차순이다.
TEST(Renderer_TerrainVisibility) {
    DrawBench bench(4);
    REQUIRE(bench.ready);
    TerrainRenderDesc hidden = TerrainAt(400.0);
    hidden.visibleInMainPass = false;
    TerrainRenderDesc far = TerrainAt(3000.0);
    far.maxDrawDistance = 500.0;
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(600.0)},
                                     {Terrain(1), TerrainAt(-2000.0)},
                                     {Terrain(2), hidden},
                                     {Terrain(3), far},
                                     {Terrain(4), TerrainAt(800.0)}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.table.GpuRow(4) == render::NoTerrainGpuRow);
    Array<uint32> visible(bench.allocator);
    REQUIRE(render::ComputeVisibleTerrain(bench.table, bench.scene.TerrainVirtualTextures().Rows(),
                                          FrontView(), bench.scheduler, bench.allocator, visible));
    REQUIRE(visible.Size() == 1);
    CHECK(visible[0] == 0);
}

// view 그리기: 불투명은 위치 전용 depth + base(cull Back), 양면은 cull None, 마스크는 머티리얼
// depth, 음수 행렬식은 Front, Wait는 빼고 센다. Wireframe view는 Wireframe 항목만(WPO 없는
// 머티리얼은 머티리얼 없음·cull None)이다. Lightmap Density view도 항목 하나이고 cull은 머티리얼의
// 것이다. 마스크만 머티리얼을 갖는다(Ignis 14.19.3절).
TEST(Renderer_TerrainViewDraws) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId twoSided[1] = {TwoSidedMaterialId};
    const RenderMaterialId masked[1] = {MaskedMaterialId};
    const RenderMaterialId textured[1] = {TextureMaterialId};
    TerrainRenderDesc sided = TerrainAt(200.0);
    sided.materials = twoSided;
    TerrainRenderDesc mask = TerrainAt(400.0);
    mask.materials = masked;
    TerrainRenderDesc mirrored = TerrainAt(600.0);
    mirrored.localToWorld.At(0, 0) = -1.0;
    TerrainRenderDesc waiting = TerrainAt(800.0);
    waiting.materials = textured;
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                                     {Terrain(1), sided},
                                     {Terrain(2), mask},
                                     {Terrain(3), mirrored},
                                     {Terrain(4), waiting}};
    REQUIRE(bench.Add(adds));
    bench.materials.context.texture = render::RenderResourceState::Pending;
    bench.materials.table.SetContext(&bench.materials.context.context);
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    for (float& cell : block) {
        cell = 1.5f;
    }

    const uint32 rows[] = {0, 1, 2, 3, 4};
    Array<TerrainDrawItem> items(bench.allocator);
    Array<TerrainDrawItem> batched(bench.allocator);
    auto appended =
        render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                       TerrainViewDrawMode::Surface, items, batched);
    REQUIRE(appended);
    CHECK(appended.Value() == 1);
    REQUIRE(items.Size() == 8);
    const RenderMaterialId draw = renderer_test::DrawMaterialId;
    CHECK(SameItem(items[0], 0, MeshPass::PositionDepth, {}, graphics::CullMode::Back) &&
          items[0].lod == 1);
    CHECK(SameItem(items[1], 0, MeshPass::BasePass, draw, graphics::CullMode::Back));
    CHECK(SameItem(items[2], 1, MeshPass::PositionDepth, {}, graphics::CullMode::None));
    CHECK(SameItem(items[3], 1, MeshPass::BasePass, TwoSidedMaterialId, graphics::CullMode::None));
    CHECK(
        SameItem(items[4], 2, MeshPass::MaterialDepth, MaskedMaterialId, graphics::CullMode::Back));
    CHECK(SameItem(items[5], 2, MeshPass::BasePass, MaskedMaterialId, graphics::CullMode::Back));
    CHECK(SameItem(items[6], 3, MeshPass::PositionDepth, {}, graphics::CullMode::Front));
    CHECK(SameItem(items[7], 3, MeshPass::BasePass, draw, graphics::CullMode::Front));

    Array<TerrainDrawItem> wire(bench.allocator);
    auto wired =
        render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                       TerrainViewDrawMode::Wireframe, wire, batched);
    REQUIRE(wired);
    CHECK(batched.IsEmpty());
    REQUIRE(wire.Size() == 4);
    for (const TerrainDrawItem& item : wire) {
        CHECK(item.pass == MeshPass::Wireframe && item.material.IsNull() &&
              item.cull == graphics::CullMode::None);
    }

    Array<TerrainDrawItem> density(bench.allocator);
    auto measured =
        render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                       TerrainViewDrawMode::LightmapDensity, density, batched);
    REQUIRE(measured);
    CHECK(measured.Value() == 1 && batched.IsEmpty());
    REQUIRE(density.Size() == 4);
    constexpr MeshPass Density = MeshPass::LightmapDensity;
    CHECK(SameItem(density[0], 0, Density, {}, graphics::CullMode::Back) && density[0].lod == 1);
    CHECK(SameItem(density[1], 1, Density, {}, graphics::CullMode::None));
    CHECK(SameItem(density[2], 2, Density, MaskedMaterialId, graphics::CullMode::Back));
    CHECK(SameItem(density[3], 3, Density, {}, graphics::CullMode::Front));
}

// 머티리얼 종류마다의 항목(45.2.12절 TNR1d2): 투명은 Translucent, 굴절 투명은 Distortion도, 물은
// SingleLayerWater, Volume 영역은 VolumetricFogVoxelize(컬 없음)이고 depth·base는 없다. 그림자는
// 물만 드리운다. Wireframe view는 Volume만 빼고 그린다. Volume 묶음의 목록 값은 GPU Scene 행이다.
TEST(Renderer_TerrainBatchedDraws) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId kinds[4] = {TranslucentMaterialId, DistortionMaterialId, WaterMaterialId,
                                       VolumeMaterialId};
    RenderTerrainAdd adds[5];
    for (uint32 index = 0; index < 4; ++index) {
        adds[index].id = Terrain(index);
        adds[index].desc = TerrainAt(200.0 * index);
        adds[index].desc.materials = Span<const RenderMaterialId>(&kinds[index], 1);
    }

    adds[4] = {Terrain(4), TerrainAt(800.0)};
    REQUIRE(bench.Add(adds));
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    for (float& cell : block) {
        cell = 2.0f;
    }

    const uint32 rows[] = {0, 1, 2, 3, 4};
    Array<TerrainDrawItem> items(bench.allocator);
    Array<TerrainDrawItem> batched(bench.allocator);
    REQUIRE(render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                           TerrainViewDrawMode::Surface, items, batched));
    REQUIRE(items.Size() == 2 && batched.Size() == 5);
    CHECK(items[0].row == 4 && items[1].row == 4);
    constexpr graphics::CullMode Back = graphics::CullMode::Back;
    CHECK(SameItem(batched[0], 0, MeshPass::Translucent, TranslucentMaterialId, Back));
    CHECK(SameItem(batched[1], 1, MeshPass::Translucent, DistortionMaterialId, Back));
    CHECK(SameItem(batched[2], 1, MeshPass::Distortion, DistortionMaterialId, Back));
    CHECK(SameItem(batched[3], 2, MeshPass::SingleLayerWater, WaterMaterialId, Back));
    CHECK(SameItem(batched[4], 3, MeshPass::VolumetricFogVoxelize, VolumeMaterialId,
                   graphics::CullMode::None));
    for (const TerrainDrawItem& item : batched) {
        CHECK(item.lod == 2);
    }

    // 간추리기에는 불투명 행의 항목만 들어가고 후보는 보이는 행마다 하나다.
    Array<uint32> indices(bench.allocator);
    Array<uint32> candidates(bench.allocator);
    Array<uint32> cullRows(bench.allocator);
    REQUIRE(render::AppendTerrainCullEntries(bench.table, bench.materials.table, rows, 0, 100,
                                             items, indices, candidates, cullRows));
    REQUIRE(items.Size() == 2 && indices.Size() == 2 && cullRows.Size() == 5);
    CHECK((candidates[0] & render::InstanceCandidateIndexMask) == 4);

    const render::TerrainBatchSource source{&bench.table, batched.View(), 3};
    Array<render::InstanceBatch> volumes(bench.allocator);
    auto skipped = render::AppendTerrainVolumeBatches(source, 100, indices, volumes, candidates);
    REQUIRE(skipped);
    REQUIRE(skipped.Value() == 0 && volumes.Size() == 1 && indices.Size() == 3 &&
            candidates.Size() == 3);
    CHECK(volumes[0].pass == MeshPass::VolumetricFogVoxelize && volumes[0].terrainRow == 3 &&
          volumes[0].terrainLodBlock == 3 && volumes[0].material == VolumeMaterialId &&
          volumes[0].offset == 2 && volumes[0].count == 1 && indices[2] == bench.table.GpuRow(3) &&
          candidates[2] == render::InstanceCandidateUnculledGroup);
    auto limited = render::AppendTerrainVolumeBatches(source, 3, indices, volumes, candidates);
    REQUIRE(limited);
    CHECK(limited.Value() == 1 && volumes.Size() == 1 && indices.Size() == 3);

    Array<TerrainDrawItem> wire(bench.allocator);
    Array<TerrainDrawItem> wireBatched(bench.allocator);
    REQUIRE(render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                           TerrainViewDrawMode::Wireframe, wire, wireBatched));
    REQUIRE(wire.Size() == 4 && wireBatched.IsEmpty());
    CHECK(wire[0].row == 0 && wire[1].row == 1 && wire[2].row == 2 && wire[3].row == 4);

    // Lightmap Density view는 투명·물도 뺀다.
    Array<TerrainDrawItem> density(bench.allocator);
    REQUIRE(render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                           TerrainViewDrawMode::LightmapDensity, density,
                                           wireBatched));
    REQUIRE(density.Size() == 1 && wireBatched.IsEmpty());
    CHECK(density[0].row == 4 && density[0].pass == MeshPass::LightmapDensity);

    Array<TerrainDrawItem> shadows(bench.allocator);
    Array<render::ShadowStaticCaster> casters(bench.allocator);
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(2000.0),
                                             block.View(), true, shadows, casters));
    REQUIRE(shadows.Size() == 2 && casters.Size() == 2);
    CHECK(shadows[0].row == 2 && shadows[1].row == 4);
}

// 편집 묶음(45.2.13절 TNR1e): hit proxy는 화면에 그리는 표면을 모두 묶고(마스크만 머티리얼 셰이더,
// 투명은 허용할 때만), 선택 깊이는 표시가 있는 행만 cull 없이 묶는다. Volume 영역과 기다리는 행은
// 없다.
TEST(Renderer_TerrainEditorBatches) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId kinds[6] = {renderer_test::DrawMaterialId,
                                       MaskedMaterialId,
                                       TranslucentMaterialId,
                                       VolumeMaterialId,
                                       WaterMaterialId,
                                       TextureMaterialId};
    constexpr uint32 Outline = 7u << render::RenderInstanceEditorOutlineShift;
    RenderTerrainAdd adds[6];
    for (uint32 index = 0; index < 6; ++index) {
        adds[index].id = Terrain(index);
        adds[index].desc = TerrainAt(200.0 * index);
        adds[index].desc.materials = Span<const RenderMaterialId>(&kinds[index], 1);
        // 행 0만 표시가 없다. 묶음 번호만 있는 것은 선택이 아니다.
        adds[index].desc.editorFlags =
            index == 0 ? Outline : Outline | render::RenderInstanceEditorSelected;
    }

    REQUIRE(bench.Add(adds));
    // 행 5의 텍스처가 아직 없다.
    bench.materials.context.texture = render::RenderResourceState::Pending;
    bench.materials.table.SetContext(&bench.materials.context.context);
    REQUIRE(bench.Pick(5).outcome == TerrainMaterialOutcome::Wait);
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    for (float& cell : block) {
        cell = 1.0f;
    }

    const uint32 rows[] = {0, 1, 2, 3, 4, 5};
    const auto same = [](const render::InstanceBatch& batch, uint32 row, MeshPass pass,
                         RenderMaterialId material, graphics::CullMode cull) noexcept {
        return batch.terrainRow == row && batch.pass == pass && batch.material == material &&
               batch.cull == cull && batch.terrainLod == 1 && batch.terrainLodBlock == 2 &&
               batch.count == 1;
    };
    constexpr graphics::CullMode Back = graphics::CullMode::Back;
    constexpr graphics::CullMode None = graphics::CullMode::None;
    Array<render::InstanceBatch> proxies(bench.allocator);
    REQUIRE(render::AppendTerrainEditorBatches(
        bench.table, bench.materials.table, rows, block.View(), 2,
        render::TerrainEditorBatchKind::HitProxy, true, proxies));
    REQUIRE(proxies.Size() == 4);
    CHECK(same(proxies[0], 0, MeshPass::HitProxy, {}, Back));
    CHECK(same(proxies[1], 1, MeshPass::HitProxy, MaskedMaterialId, Back));
    CHECK(same(proxies[2], 2, MeshPass::HitProxyTranslucent, {}, Back));
    CHECK(same(proxies[3], 4, MeshPass::HitProxy, {}, Back));
    proxies.Clear();
    REQUIRE(render::AppendTerrainEditorBatches(
        bench.table, bench.materials.table, rows, block.View(), 2,
        render::TerrainEditorBatchKind::HitProxy, false, proxies));
    REQUIRE(proxies.Size() == 3);
    CHECK(proxies[2].terrainRow == 4);

    // 선택은 투명을 허용하지 않아도 넣는다.
    Array<render::InstanceBatch> selection(bench.allocator);
    REQUIRE(render::AppendTerrainEditorBatches(
        bench.table, bench.materials.table, rows, block.View(), 2,
        render::TerrainEditorBatchKind::Selection, false, selection));
    REQUIRE(selection.Size() == 3);
    CHECK(same(selection[0], 1, MeshPass::EditorSelection, MaskedMaterialId, None));
    CHECK(same(selection[1], 2, MeshPass::EditorSelection, {}, None));
    CHECK(same(selection[2], 4, MeshPass::EditorSelection, {}, None));
}

// custom depth 묶음(37.5s절 6): 켠 행만, 마스크만 머티리얼 셰이더로, stencil 값과 쓰는 방식을 담아
// 묶는다. custom depth를 쓰지 않는 투명, Volume 영역, 기다리는 행, LOD 칸이 없는 행은 없다.
TEST(Renderer_TerrainCustomDepthBatches) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId kinds[7] = {renderer_test::DrawMaterialId,
                                       renderer_test::DrawMaterialId,
                                       MaskedMaterialId,
                                       TranslucentMaterialId,
                                       VolumeMaterialId,
                                       WaterMaterialId,
                                       TextureMaterialId};
    RenderTerrainAdd adds[7];
    for (uint32 index = 0; index < 7; ++index) {
        adds[index].id = Terrain(index);
        adds[index].desc = TerrainAt(200.0 * index);
        adds[index].desc.materials = Span<const RenderMaterialId>(&kinds[index], 1);
        // 행 0만 끈다.
        adds[index].desc.renderCustomDepth = index != 0;
        adds[index].desc.customDepthStencilValue = static_cast<uint8>(10 + index);
        adds[index].desc.customDepthStencilMask =
            index == 2 ? render::RenderStencilMask::Mask8 : render::RenderStencilMask::Default;
    }

    REQUIRE(bench.Add(adds));
    bench.materials.context.texture = render::RenderResourceState::Pending;
    bench.materials.table.SetContext(&bench.materials.context.context);
    REQUIRE(bench.Pick(6).outcome == TerrainMaterialOutcome::Wait);
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    for (float& cell : block) {
        cell = 1.0f;
    }

    const uint32 rows[] = {0, 1, 2, 3, 4, 5, 6};
    Array<render::InstanceBatch> batches(bench.allocator);
    REQUIRE(render::AppendTerrainCustomDepthBatches(bench.table, bench.materials.table, rows,
                                                    block.View(), 3, batches));
    REQUIRE(batches.Size() == 3);
    const uint32 expected[] = {1, 2, 5};
    for (uint32 index = 0; index < 3; ++index) {
        const render::InstanceBatch& batch = batches[index];
        CHECK(batch.pass == MeshPass::CustomDepth && batch.terrainRow == expected[index]);
        CHECK(batch.terrainLod == 1 && batch.terrainLodBlock == 3 && batch.count == 1);
        CHECK(batch.cull == graphics::CullMode::Back);
        CHECK(batch.customStencilValue == 10 + expected[index]);
    }

    CHECK(batches[0].material.IsNull() && batches[1].material == MaskedMaterialId &&
          batches[2].material.IsNull());
    CHECK(batches[0].customStencilMask == render::RenderStencilMask::Default &&
          batches[1].customStencilMask == render::RenderStencilMask::Mask8);

    batches.Clear();
    REQUIRE(render::AppendTerrainCustomDepthBatches(bench.table, bench.materials.table, rows,
                                                    Span<const float>(), 3, batches));
    CHECK(batches.IsEmpty());

    TerrainRenderDesc unknown = TerrainAt(0.0);
    unknown.customDepthStencilMask =
        static_cast<render::RenderStencilMask>(render::RenderStencilMaskCount);
    CHECK(RenderTerrainTable::ValidateDesc(unknown) != nullptr);
}

// 선택 표시 갱신(45.2.13절 TNR1e): 그 행을 GPU Scene에 다시 올리지만 행 revision과 그림자 서명은
// 그대로다. 모르는 비트가 있는 값과 살아 있지 않은 id는 받지 않는다.
TEST(Renderer_TerrainEditorFlagsKeepRevision) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc unknown = TerrainAt(0.0);
    unknown.editorFlags = render::RenderInstanceVisible;
    CHECK(RenderTerrainTable::ValidateDesc(unknown) != nullptr);
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    REQUIRE(bench.Add(adds));
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    for (float& cell : block) {
        cell = 0.0f;
    }

    const auto shadows = [&](Array<render::ShadowStaticCaster>& casters) noexcept {
        Array<TerrainDrawItem> items(bench.allocator);
        return render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                                block.View(), true, items, casters)
                   .IsOk() &&
               casters.Size() == 2;
    };
    Array<render::ShadowStaticCaster> before(bench.allocator);
    REQUIRE(shadows(before));
    const uint64 revision = bench.table.Revision(1);
    constexpr uint32 Outline = 5;
    const uint32 selected = render::RenderInstanceEditorSelected |
                            (Outline << render::RenderInstanceEditorOutlineShift);
    const render::RenderTerrainEditorFlagsUpdate updates[] = {
        {Terrain(1), selected}, {Terrain(0), render::RenderInstanceVisible}, {Terrain(1, 9), 0}};
    SceneChangeList changes;
    changes.terrainEditorFlagUpdates = updates;
    CHECK(render::HasSceneChanges(changes));
    REQUIRE(bench.Apply(changes));
    CHECK(bench.table.Revision(1) == revision);
    CHECK(bench.table.Desc(1).editorFlags == selected && bench.table.Desc(0).editorFlags == 0);
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadRanges()[0].firstRow == bench.table.GpuRow(1) &&
          bench.gpu.UploadRanges()[0].rowCount == 1);
    CHECK(bench.gpu.UploadData()[render::GpuSceneCurrentPositionFloat4].w ==
          static_cast<float>(render::GpuSceneInstanceFlagSingleSampleShadow |
                             render::GpuSceneInstanceFlagEditorSelected |
                             (Outline << render::GpuSceneInstanceEditorOutlineShift)));
    Array<render::ShadowStaticCaster> after(bench.allocator);
    REQUIRE(shadows(after));
    CHECK((before[0] == after[0] && before[1] == after[1]));
}

// custom primitive data 갱신(58.6절): 값이 달라진 행만 GPU Scene에 다시 올리고 행 revision은
// 그대로다. 그림자 서명은 깊이가 머티리얼을 읽는 지형만 달라진다. 죽은 id는 받지 않는다.
TEST(Renderer_TerrainCustomPrimitiveDataKeepsRevision) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId masked[1] = {MaskedMaterialId};
    const float first[] = {0.25f};
    RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    adds[1].desc.materials = masked;
    adds[1].desc.customPrimitiveData = first;
    REQUIRE(bench.Add(adds));
    // 행 배열이 자라면 행이 옮겨지므로 desc가 행 안의 값을 가리키지 않는다.
    CHECK(bench.table.Desc(1).customPrimitiveData.IsEmpty());
    CHECK(bench.table.CustomPrimitiveDataHash(0) == 0 &&
          bench.table.CustomPrimitiveDataHash(1) != 0);
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    for (float& cell : block) {
        cell = 0.0f;
    }

    const auto shadows = [&](Array<render::ShadowStaticCaster>& casters) noexcept {
        Array<TerrainDrawItem> items(bench.allocator);
        return render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                                block.View(), true, items, casters)
                   .IsOk() &&
               casters.Size() == 2;
    };
    Array<render::ShadowStaticCaster> before(bench.allocator);
    REQUIRE(shadows(before));
    const uint64 revisions[] = {bench.table.Revision(0), bench.table.Revision(1)};
    const uint64 changeCount = bench.table.ChangeCount();
    const float next[] = {0.5f, 2.0f};
    const render::RenderTerrainCustomPrimitiveDataUpdate updates[] = {
        {Terrain(0), next}, {Terrain(1), next}, {Terrain(1, 9), first}};
    SceneChangeList changes;
    changes.terrainCustomPrimitiveDataUpdates = updates;
    CHECK(render::HasDrawnSceneChanges(changes) && render::HasSceneChanges(changes));
    REQUIRE(bench.Apply(changes));
    CHECK(bench.table.ContractViolations() == 1);
    CHECK(bench.table.Revision(0) == revisions[0] && bench.table.Revision(1) == revisions[1]);
    CHECK(bench.table.ChangeCount() == changeCount);
    CHECK(bench.table.CustomPrimitiveDataHash(0) == bench.table.CustomPrimitiveDataHash(1));
    CHECK(!bench.gpu.UploadRanges().IsEmpty());
    Array<render::ShadowStaticCaster> after(bench.allocator);
    REQUIRE(shadows(after));
    CHECK(before[0] == after[0] && !(before[1] == after[1]));

    // 같은 값과 뒤에 붙은 0은 바뀐 것이 아니다.
    const float same[] = {0.5f, 2.0f, 0.0f};
    const render::RenderTerrainCustomPrimitiveDataUpdate repeated[] = {{Terrain(0), same},
                                                                       {Terrain(1), same}};
    changes.terrainCustomPrimitiveDataUpdates = repeated;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.UploadRanges().IsEmpty());

    // 값 교체는 자기 값을 싣는다.
    TerrainRenderDesc replaced = adds[1].desc;
    const RenderTerrainUpdate update[] = {{Terrain(1), replaced}};
    SceneChangeList replacing;
    replacing.terrainUpdates = update;
    REQUIRE(bench.Apply(replacing));
    Array<render::ShadowStaticCaster> restored(bench.allocator);
    REQUIRE(shadows(restored));
    CHECK(restored[1].materialRevision == before[1].materialRevision);
}

// GPU 간추리기 항목(45.2.12절 TNR1d1): 항목은 기존 목록 뒤에 이어 붙고 값은 GPU Scene 행이다. 후보
// 번호는 메시 후보 다음부터 보이는 행 순서이고(기다리는 행도 자리를 차지한다) depth는 DepthGroup,
// base는 FinalGroup이다. 정점을 옮기는 머티리얼의 후보만 늘 보임 bit를 갖는다.
TEST(Renderer_TerrainCullEntries) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId wpo[1] = {WpoMaterialId};
    const RenderMaterialId textured[1] = {TextureMaterialId};
    TerrainRenderDesc waiting = TerrainAt(200.0);
    waiting.materials = textured;
    TerrainRenderDesc moving = TerrainAt(400.0);
    moving.materials = wpo;
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                                     {Terrain(1), waiting},
                                     {Terrain(2), moving},
                                     {Terrain(3), TerrainAt(600.0)}};
    REQUIRE(bench.Add(adds));
    bench.materials.context.texture = render::RenderResourceState::Pending;
    bench.materials.table.SetContext(&bench.materials.context.context);
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    const uint32 rows[] = {0, 1, 2, 3};
    Array<TerrainDrawItem> items(bench.allocator);
    Array<TerrainDrawItem> batched(bench.allocator);
    REQUIRE(render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                           TerrainViewDrawMode::Surface, items, batched));
    REQUIRE(items.Size() == 6 && batched.IsEmpty());
    for (const TerrainDrawItem& item : items) {
        CHECK(item.listEntry == render::NoTerrainListEntry);
    }

    // 앞에 메시 항목 셋과 메시 후보 일곱이 있다.
    constexpr uint32 MeshEntries = 3;
    constexpr uint32 MeshCandidates = 7;
    Array<uint32> indices(bench.allocator);
    Array<uint32> candidates(bench.allocator);
    Array<uint32> cullRows(bench.allocator);
    REQUIRE(indices.TryResize(MeshEntries) && candidates.TryResize(MeshEntries));
    REQUIRE(cullRows.TryPushBack(99));
    Array<TerrainDrawItem> all(bench.allocator);
    for (const TerrainDrawItem& item : items) {
        REQUIRE(all.TryPushBack(item));
    }

    auto skipped =
        render::AppendTerrainCullEntries(bench.table, bench.materials.table, rows, MeshCandidates,
                                         100, all, indices, candidates, cullRows);
    REQUIRE(skipped);
    CHECK(skipped.Value() == 0);
    REQUIRE(all.Size() == 6 && indices.Size() == MeshEntries + 6 &&
            candidates.Size() == MeshEntries + 6);
    REQUIRE(cullRows.Size() == 4);
    for (uint32 row = 0; row < 4; ++row) {
        const uint32 always = row == 2 ? render::InstanceCullAlwaysVisibleBit : 0u;
        CHECK(cullRows[row] == (bench.table.GpuRow(row) | always));
    }

    for (uint32 index = 0; index < all.Size(); ++index) {
        const TerrainDrawItem& item = all[index];
        const uint32 group = item.pass == MeshPass::BasePass ? render::InstanceCandidateFinalGroup
                                                             : render::InstanceCandidateDepthGroup;
        CHECK(item.listEntry == MeshEntries + index);
        CHECK(indices[item.listEntry] == bench.table.GpuRow(item.row));
        CHECK(candidates[item.listEntry] == ((MeshCandidates + item.row) | group));
        CHECK(SameItem(item, items[index].row, items[index].pass, items[index].material,
                       items[index].cull));
    }

    // 상한이 depth 하나까지만 허용하면 그 행은 depth와 base를 함께 뺀다. 후보 번호는 밀리지 않는다.
    Array<TerrainDrawItem> limited(bench.allocator);
    for (const TerrainDrawItem& item : items) {
        REQUIRE(limited.TryPushBack(item));
    }

    REQUIRE(indices.TryResize(MeshEntries) && candidates.TryResize(MeshEntries));
    auto dropped =
        render::AppendTerrainCullEntries(bench.table, bench.materials.table, rows, MeshCandidates,
                                         MeshEntries + 5, limited, indices, candidates, cullRows);
    REQUIRE(dropped);
    CHECK(dropped.Value() == 2);
    REQUIRE(limited.Size() == 4 && indices.Size() == MeshEntries + 4 && cullRows.Size() == 4);
    CHECK(limited[2].row == 2 && limited[3].row == 2 &&
          (candidates[limited[3].listEntry] & render::InstanceCandidateIndexMask) ==
              MeshCandidates + 2);
}

// 간추리기 항목 범위와 묶음 시작: 앞에 다른 view의 항목이 있고(범위 시작 ≠ 0) 인스턴스 여럿인 메시
// 묶음 뒤에 지형 항목이 온다. 지형 항목의 시작은 자기 자리다(0이거나 메시 묶음 시작이면 간추린
// 목록에서 메시 자리를 덮어쓴다). 목록에 넣지 않은 지형 항목(listEntry 없음)은 세지 않는다.
TEST(Renderer_InstanceCullLists) {
    constexpr uint32 First = 10;
    render::InstanceBatch depth;
    depth.offset = First;
    depth.count = 3;
    render::InstanceBatch base;
    base.offset = First + 3;
    base.count = 2;
    const render::InstanceBatch empty;
    const render::InstanceBatch depthList[] = {depth, empty};
    const render::InstanceBatch baseList[] = {base};
    const Span<const render::InstanceBatch> lists[] = {depthList, baseList};
    TerrainDrawItem terrain[3];
    terrain[0].listEntry = First + 5;
    terrain[1].listEntry = First + 6;

    const render::InstanceCullRange range = render::FindInstanceCullRange(lists, terrain);
    CHECK(range.begin == First && range.count == 7 && range.covered == 7);
    CHECK(range.IsContiguous());
    uint32 starts[7] = {};
    render::FillInstanceCullStarts(range, lists, terrain, starts);
    const uint32 expected[7] = {First, First, First, First + 3, First + 3, First + 5, First + 6};
    for (uint32 index = 0; index < 7; ++index) {
        CHECK(starts[index] == expected[index]);
    }

    // 사이에 다른 view의 항목이 끼면 이어지지 않는다.
    terrain[1].listEntry = First + 7;
    const render::InstanceCullRange broken = render::FindInstanceCullRange(lists, terrain);
    CHECK(broken.count == 8 && broken.covered == 7 && !broken.IsContiguous());

    // 입자 묶음은 목록에 항목이 없다. offset은 입자 색인 자리라 범위에도 시작에도 들지 않는다.
    terrain[1].listEntry = First + 6;
    render::InstanceBatch particles;
    particles.particleDraw = 0;
    particles.offset = 0;
    particles.count = 100;
    const render::InstanceBatch mixedList[] = {particles, depth, particles};
    const Span<const render::InstanceBatch> mixedLists[] = {mixedList, baseList};
    const render::InstanceCullRange mixed = render::FindInstanceCullRange(mixedLists, terrain);
    CHECK(mixed.begin == First && mixed.count == 7 && mixed.covered == 7 && mixed.IsContiguous());
    uint32 mixedStarts[7] = {};
    render::FillInstanceCullStarts(mixed, mixedLists, terrain, mixedStarts);
    for (uint32 index = 0; index < 7; ++index) {
        CHECK(mixedStarts[index] == expected[index]);
    }

    // 간추리는 pass의 입자 묶음은 입자가 몇이든 항목 하나다. 지형 뒤의 목록(반투명)도 이어진다.
    render::InstanceBatch listed = particles;
    listed.listEntry = First + 7;
    render::InstanceBatch glass;
    glass.offset = First + 8;
    glass.count = 2;
    const render::InstanceBatch translucentList[] = {listed, glass};
    const Span<const render::InstanceBatch> allLists[] = {mixedList, baseList, translucentList};
    const render::InstanceCullRange whole = render::FindInstanceCullRange(allLists, terrain);
    CHECK(whole.begin == First && whole.count == 10 && whole.covered == 10 && whole.IsContiguous());
    uint32 wholeStarts[10] = {};
    render::FillInstanceCullStarts(whole, allLists, terrain, wholeStarts);
    for (uint32 index = 0; index < 7; ++index) {
        CHECK(wholeStarts[index] == expected[index]);
    }

    CHECK(wholeStarts[7] == First + 7);
    CHECK(wholeStarts[8] == First + 8 && wholeStarts[9] == First + 8);

    // 지형만 있는 view와 빈 view다.
    const Span<const Span<const render::InstanceBatch>> none;
    terrain[1].listEntry = First + 6;
    const render::InstanceCullRange only = render::FindInstanceCullRange(none, terrain);
    CHECK(only.begin == First + 5 && only.count == 2 && only.IsContiguous());
    const render::InstanceCullRange nothing =
        render::FindInstanceCullRange(none, Span<const TerrainDrawItem>());
    CHECK(nothing.begin == 0 && nothing.count == 0 && nothing.IsContiguous());
}

// 그림자 caster: castShadow 끔·겹치지 않음은 빠지고 숨은 행(mainPass 끔)은 들어간다. 마스크는
// ShadowMaterial, 나머지는 ShadowDepth다. split이면 서명(행 bit | 행, revision·heightmap revision·
// LOD)을 붙이고 아니면 붙이지 않는다. LOD·heightmap revision·값이 바뀌면 서명이 바뀐다.
TEST(Renderer_TerrainShadowCasters) {
    DrawBench bench;
    REQUIRE(bench.ready);
    // 값(텍스처)을 바꿀 수 있는 마스크 머티리얼이다.
    renderer_test::TestMaterialOptions options = DrawBench::MaskedOptions();
    options.usesTexture = true;
    const renderer_test::TestMaterial maskedTexture(bench.allocator, options);
    REQUIRE(maskedTexture.ready &&
            bench.materials.table.Add(MaskedTextureMaterialId, maskedTexture.Desc()));
    const RenderMaterialId masked[1] = {MaskedTextureMaterialId};
    TerrainRenderDesc noShadow = TerrainAt(200.0);
    noShadow.castShadow = false;
    TerrainRenderDesc hidden = TerrainAt(400.0);
    hidden.visibleInMainPass = false;
    hidden.materials = masked;
    hidden.heightmapRevision = 7;
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                                     {Terrain(1), noShadow},
                                     {Terrain(2), hidden},
                                     {Terrain(3), TerrainAt(5000.0)}};
    REQUIRE(bench.Add(adds));
    Array<float> block(bench.allocator);
    REQUIRE(block.TryResize(bench.table.LodCellCount()));
    for (float& cell : block) {
        cell = 2.25f;
    }

    Array<TerrainDrawItem> items(bench.allocator);
    Array<render::ShadowStaticCaster> casters(bench.allocator);
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, items, casters));
    REQUIRE(items.Size() == 2 && casters.Size() == 2);
    CHECK(SameItem(items[0], 0, MeshPass::ShadowDepth, {}, graphics::CullMode::Back) &&
          items[0].lod == 2);
    CHECK(SameItem(items[1], 2, MeshPass::ShadowMaterial, MaskedTextureMaterialId,
                   graphics::CullMode::Back));
    CHECK(casters[0].row == (render::TerrainShadowCasterRowBit | 0u) &&
          casters[1].row == (render::TerrainShadowCasterRowBit | 2u));
    CHECK(casters[1].shapeFrame == render::TerrainShadowShapeFrame(bench.table.Revision(2), 7, 2));
    CHECK(casters[0].materialRevision ==
              bench.materials.table.Find(renderer_test::DrawMaterialId)->shadowRevision &&
          casters[1].materialRevision ==
              bench.materials.table.Find(MaskedTextureMaterialId)->shadowRevision);
    CHECK(render::TerrainShadowShapeFrame(1, 7, 2) != render::TerrainShadowShapeFrame(1, 7, 3) &&
          render::TerrainShadowShapeFrame(1, 7, 2) != render::TerrainShadowShapeFrame(1, 8, 2) &&
          render::TerrainShadowShapeFrame(1, 7, 2) != render::TerrainShadowShapeFrame(2, 7, 2));

    // 마스크 머티리얼의 값(텍스처)만 바꾸면 그 caster의 서명만 바뀐다(45.2.11절 TNR1c0).
    const render::ShadowStaticCaster kept[] = {casters[0], casters[1]};
    const render::RenderTextureRef swapped[] = {{SlotHandle{8, 1}}};
    render::RenderMaterialUpdate values;
    values.id = MaskedTextureMaterialId;
    values.textures = swapped;
    const render::RenderTextureExtent swappedExtents[] = {{64, 64, 1}};
    values.textureExtents = swappedExtents;
    REQUIRE(bench.materials.table.Update(values));
    items.Clear();
    casters.Clear();
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, items, casters));
    REQUIRE(casters.Size() == 2);
    CHECK(casters[0] == kept[0]);
    CHECK(casters[1].shapeFrame == kept[1].shapeFrame && !(casters[1] == kept[1]));

    // 엔진 기본을 바꿔도 그것으로 그리지 않는 caster의 서명은 그대로다.
    const render::ShadowStaticCaster beforeDefault = casters[1];
    REQUIRE(bench.materials.table.SetEngineDefault(TwoSidedMaterialId));
    items.Clear();
    casters.Clear();
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, items, casters));
    REQUIRE(casters.Size() == 2);
    CHECK(casters[0] == kept[0] && casters[1] == beforeDefault);

    // 양면 시전은 cull을 끈다(53.3절).
    TerrainRenderDesc twoSided = TerrainAt(0.0);
    twoSided.castShadowTwoSided = true;
    const RenderTerrainUpdate twoSidedUpdates[] = {{Terrain(0), twoSided}};
    SceneChangeList twoSidedChange;
    twoSidedChange.terrainUpdates = twoSidedUpdates;
    REQUIRE(bench.Apply(twoSidedChange));
    items.Clear();
    casters.Clear();
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, items, casters));
    REQUIRE(items.Size() == 2);
    CHECK(SameItem(items[0], 0, MeshPass::ShadowDepth, {}, graphics::CullMode::None));

    // 나누지 않는 view는 서명이 없다.
    items.Clear();
    casters.Clear();
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), false, items, casters));
    CHECK(items.Size() == 2 && casters.IsEmpty());

    // 값 교체는 revision을 올려 서명을 바꾼다.
    const uint64 before = render::TerrainShadowShapeFrame(bench.table.Revision(0), 0, 2);
    const RenderTerrainUpdate updates[] = {{Terrain(0), TerrainAt(0.0)}};
    SceneChangeList update;
    update.terrainUpdates = updates;
    REQUIRE(bench.Apply(update));
    items.Clear();
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, items, casters));
    REQUIRE(casters.Size() == 2);
    CHECK(casters[0].shapeFrame != before);
}

// 프레임 자료: LOD 영역(view 블록을 잇고 float 넷씩, 남는 칸 −1) 뒤에 레코드(행 오름차순 —
// 그리지 않는 행은 NoTerrainRecord)가 오고 레코드 GPU 행 칸은 bit 그대로다. 상한을 넘으면 비우고
// overLimit이다. 지형이 없으면 비었다.
TEST(Renderer_TerrainFrameLayout) {
    DrawBench bench(2);
    REQUIRE(bench.ready);
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                                     {Terrain(2), TerrainAt(400.0)},
                                     {Terrain(3), TerrainAt(800.0)}};
    REQUIRE(bench.Add(adds));
    // GPU 행이 둘뿐이라 행 3은 기다린다(레코드 없음).
    REQUIRE(bench.table.GpuRow(3) == render::NoTerrainGpuRow);
    const uint32 cells = bench.table.LodCellCount();
    Array<float> first(bench.allocator);
    Array<float> second(bench.allocator);
    REQUIRE(first.TryResize(cells) && second.TryResize(cells));
    for (uint32 cell = 0; cell < cells; ++cell) {
        first[cell] = static_cast<float>(cell);
        second[cell] = 10.0f + static_cast<float>(cell);
    }

    const Span<const float> blocks[] = {first.View(), second.View()};
    render::TerrainFrame frame(bench.allocator);
    REQUIRE(render::BuildTerrainFrame(bench.table, blocks, 1u << 20, frame));
    CHECK(!frame.overLimit && frame.lodCellCount == cells);
    const uint32 lodElements = (2 * cells + 3) / 4;
    CHECK(frame.lodElementCount == lodElements);
    REQUIRE(frame.data.Size() == lodElements + 2 * render::TerrainRecordFloat4Count);
    for (uint32 index = 0; index < lodElements * 4; ++index) {
        const float value = frame.data[index / 4][index % 4];
        const float expected = index < cells       ? static_cast<float>(index)
                               : index < 2 * cells ? 10.0f + static_cast<float>(index - cells)
                                                   : render::TerrainMissingLod;
        CHECK(value == expected);
    }

    REQUIRE(frame.recordOfRow.Size() == 4);
    CHECK(frame.recordOfRow[0] == lodElements && frame.recordOfRow[1] == render::NoTerrainRecord &&
          frame.recordOfRow[2] == lodElements + render::TerrainRecordFloat4Count &&
          frame.recordOfRow[3] == render::NoTerrainRecord);
    const shader::ShaderFloat4& instance =
        frame.data[frame.recordOfRow[2] + render::TerrainRecordInstanceFloat4];
    const uint32 gpuRow = bench.table.GpuRow(2);
    CHECK(instance.x == static_cast<float>(gpuRow & 0xFFFFu) &&
          instance.y == static_cast<float>(gpuRow >> 16) && instance.z == 0.0f);
    const shader::ShaderFloat4& size =
        frame.data[frame.recordOfRow[0] + render::TerrainRecordHeightmapSizeFloat4];
    CHECK(size.x == 256.0f && size.y == 128.0f);

    // 상한을 넘으면 비우고 레코드도 없다.
    REQUIRE(render::BuildTerrainFrame(bench.table, blocks, lodElements, frame));
    CHECK(frame.overLimit && frame.data.IsEmpty() &&
          frame.recordOfRow[0] == render::NoTerrainRecord);

    // view가 없으면 LOD 영역이 없고 레코드만 있다.
    REQUIRE(render::BuildTerrainFrame(bench.table, {}, 1u << 20, frame));
    CHECK(frame.lodElementCount == 0 && frame.recordOfRow[0] == 0 &&
          frame.data.Size() == 2 * render::TerrainRecordFloat4Count);
}

// view 강제 LOD: −1(기본)과 0 이상은 받고 −1 미만은 거부하며 RenderView로 옮긴다.
TEST(Renderer_ViewForcedLod) {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.renderSize = IntVec2(64, 64);
    desc.bufferSize = IntVec2(64, 64);
    CHECK(desc.forcedLod == -1 && render::ValidateViewDesc(desc) == nullptr);
    desc.forcedLod = 3;
    auto made = render::MakeRenderView(desc);
    REQUIRE(made);
    CHECK(made.Value().forcedLod == 3);
    desc.forcedLod = -2;
    CHECK(render::ValidateViewDesc(desc) != nullptr && !render::MakeRenderView(desc));
}

// Renderer 통합: ApplyFrame이 view마다 지형 가시성·LOD 블록·그리기 항목을, 그림자 view마다 지형
// caster를(LOD 블록은 cascade의 view), 프레임 자료(LOD 영역 + 레코드)를 만든다.
// terrain.allow_shadows 끔은 caster를 없애고 terrain.forced_lod는 그리는 LOD를 정한다.
TEST(Renderer_TerrainFrameIntegration) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(600.0)},
                                     {Terrain(1), TerrainAt(-3000.0)}};
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, -1.0);
    sun.tangent = Vec3d(1.0, 0.0, 0.0);
    sun.color = Vec3d(1.0, 1.0, 1.0);
    sun.castShadows = true;
    const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.horizontalFov = math::HalfPi<double>;
    view.nearPlane = 10.0;
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    const render::ViewDesc views[] = {view};
    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = views;
    packet.changes.materialAdds = materialAdds;
    packet.changes.terrainAdds = adds;
    packet.changes.lightAdds = lights;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    const render::RenderViewResult& result = renderer.Views()[0];
    REQUIRE(result.visibleTerrain.Size() == 1);
    CHECK(result.visibleTerrain[0] == 0 && result.terrainWaiting == 0);
    REQUIRE(result.terrainDraws.Size() == 2);
    CHECK(SameItem(result.terrainDraws[0], 0, MeshPass::PositionDepth, {},
                   graphics::CullMode::Back) &&
          SameItem(result.terrainDraws[1], 0, MeshPass::BasePass, renderer_test::DrawMaterialId,
                   graphics::CullMode::Back));
    // 간추리기 항목(45.2.12절): 메시가 없으므로 view의 항목은 지형 둘이고 후보는 하나다.
    REQUIRE(result.terrainCullRows.Size() == 1);
    REQUIRE(renderer.InstanceIndices().Size() >= 2 && renderer.InstanceCandidates().Size() >= 2);
    for (uint32 index = 0; index < 2; ++index) {
        CHECK(result.terrainDraws[index].listEntry == index);
        CHECK(renderer.InstanceIndices()[index] == result.terrainCullRows[0]);
        CHECK((renderer.InstanceCandidates()[index] & render::InstanceCandidateIndexMask) == 0);
    }

    const render::TerrainFrame& frame = renderer.Terrain();
    CHECK(!frame.overLimit && frame.lodCellCount == result.terrainLods.Size());
    REQUIRE(frame.recordOfRow.Size() == 2);
    CHECK(frame.recordOfRow[0] == frame.lodElementCount &&
          frame.recordOfRow[1] == frame.lodElementCount + render::TerrainRecordFloat4Count &&
          frame.data.Size() == frame.lodElementCount + 2 * render::TerrainRecordFloat4Count);

    // cascade caster는 그 view의 LOD 블록을 쓴다.
    const render::ShadowFrame& shadows = renderer.Shadows();
    uint32 casters = 0;
    for (usize index = 0; index < shadows.ranges.Size(); ++index) {
        const render::ShadowViewBatches& range = shadows.ranges[index];
        casters += range.terrainCount;
        CHECK(range.terrainLodBlock == 0);
        CHECK(range.terrainOffset + range.terrainCount <= shadows.terrainDraws.Size());
    }

    CHECK(casters > 0 && casters == shadows.terrainDraws.Size());
    for (const TerrainDrawItem& item : shadows.terrainDraws) {
        CHECK(item.pass == MeshPass::ShadowDepth && item.listEntry == render::NoTerrainListEntry);
    }

    // 그림자 끔·강제 LOD 3이다.
    render::TerrainRenderSettings settings;
    settings.allowShadows = false;
    settings.forcedLod = 3;
    renderer.SetTerrainSettings(settings);
    render::RendererFramePacket next;
    next.scene = Scene;
    next.views = views;
    REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
    CHECK(renderer.Shadows().terrainDraws.IsEmpty());
    REQUIRE(renderer.Views()[0].terrainDraws.Size() == 2);
    CHECK(renderer.Views()[0].terrainDraws[0].lod == 3 &&
          renderer.Views()[0].terrainDraws[1].lod == 3);

    // 편집 view(45.2.13절 TNR1e): 보이는 지형만 묶고, "GPU Scene 행 → id" 값은 마커를 더한 index와
    // generation이다.
    CHECK(renderer.Views()[0].hitProxyBatches.IsEmpty() && !renderer.Views()[0].editorSelection);
    render::ViewDesc editorViews[] = {view};
    editorViews[0].editorView = true;
    render::EditorPickRequest pick;
    pick.view = view.id;
    pick.request = 1;
    pick.kind = render::EditorPickKind::Point;
    pick.point = IntVec2(32, 32);
    const render::RenderTerrainEditorFlagsUpdate flags[] = {
        {Terrain(0), render::RenderInstanceEditorSelected},
        {Terrain(1), render::RenderInstanceEditorSelected}};
    render::RendererFramePacket editor;
    editor.scene = Scene;
    editor.views = editorViews;
    editor.editorPicks = Span<const render::EditorPickRequest>(&pick, 1);
    editor.changes.terrainEditorFlagUpdates = flags;
    REQUIRE(renderer.ApplyFrame(editor, renderer.FrameNumber() + 1));
    const render::RenderViewResult& edited = renderer.Views()[0];
    REQUIRE((edited.editorHitProxy && edited.editorSelection));
    REQUIRE((edited.hitProxyBatches.Size() == 1 && edited.selectionBatches.Size() == 1));
    CHECK(edited.hitProxyBatches[0].terrainRow == 0 && edited.hitProxyBatches[0].terrainLod == 3 &&
          edited.hitProxyBatches[0].terrainLodBlock == 0);
    CHECK(edited.selectionBatches[0].terrainRow == 0 &&
          edited.selectionBatches[0].pass == MeshPass::EditorSelection);
    uint32 terrainIds = 0;
    const Span<const uint32> ids = renderer.EditorPickInstanceIds();
    for (usize at = 0; at < ids.Size(); at += render::EditorPickInstanceIdWords) {
        if ((ids[at] & render::EditorPickTerrainMarker) != 0 && ids[at + 1] != 0) {
            ++terrainIds;
            CHECK((ids[at] & ~render::EditorPickTerrainMarker) < 2 && ids[at + 1] == 1);
            CHECK(ids[at + 2] == 0 && ids[at + 3] == 0);
        }
    }

    CHECK(terrainIds == 2);
}

} // namespace terrain_draws_tests_file
