#include "TerrainDrawBench.h"

#include <RenderData/RendererFramePacket.h>
#include <RenderData/TerrainEditorDisplay.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderTerrainEditorDisplays.h>
#include <Renderer/Renderer.h>
#include <TestSupport/Test.h>

// 지형 편집 표시 시험이다(Docs/Design/Renderer 45.2.14절 TNR5): 바탕 머티리얼 바꾸기(LOD 번호, 받을
// 수 없는 머티리얼, 기다림), 덧그리기(순서, 받을 수 없는 머티리얼, wireframe), 표시만 바뀐 갱신이
// 행 revision과 그림자를 바꾸지 않음, 머티리얼 사용자 수, 렌더러 view(editor view만, Wireframe
// view).
using namespace rocks;

namespace terrain_editor_display_tests_file {

using namespace rocks::terrain_draw_bench;

using render::RenderTerrainEditorDisplayUpdate;
using render::TerrainEditorOverlay;

namespace {

constexpr const char* RejectedDisplayTemplate =
    "Terrain row {Row} cannot use material {Material}:{Generation} as an editor {Role}: {Reason}";

// component 둘(행 0·1)이 있는 bench의 LOD 블록(모두 lod)이다.
bool FillBlock(const DrawBench& bench, float lod, Array<float>& block) noexcept {
    if (!block.TryResize(bench.table.LodCellCount())) {
        return false;
    }

    for (float& cell : block) {
        cell = lod;
    }

    return true;
}

bool ApplyDisplay(DrawBench& bench, const RenderTerrainEditorDisplayUpdate& update) noexcept {
    SceneChangeList changes;
    changes.terrainEditorDisplayUpdates = Span<const RenderTerrainEditorDisplayUpdate>(&update, 1);
    return render::HasSceneChanges(changes) && bench.Apply(changes);
}

} // namespace

// 바탕: LOD n은 min(n, 수 - 1)번 머티리얼로 그린다. editor view가 아니면 원래 머티리얼이다. 투명은
// 받지 않고(Error 한 번) 기다리는 머티리얼은 알리지 않고 원래 머티리얼로 그린다. 그림자와
// revision은 그대로다.
TEST(Renderer_TerrainEditorDisplayBase) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    REQUIRE(bench.Add(adds));
    const uint64 revision = bench.table.Revision(0);
    const RenderMaterialId base[] = {TwoSidedMaterialId, MaskedMaterialId};
    REQUIRE(ApplyDisplay(bench, {Terrain(0), base, {}}));
    CHECK(bench.table.Revision(0) == revision);
    CHECK(bench.table.EditorDisplays().Count() == 1);

    const uint32 rows[] = {0, 1};
    const auto baseOf = [&](float lod, bool editorView, RenderMaterialId& first,
                            RenderMaterialId& second) noexcept {
        Array<float> block(bench.allocator);
        Array<TerrainDrawItem> items(bench.allocator);
        Array<TerrainDrawItem> batched(bench.allocator);
        if (!FillBlock(bench, lod, block) ||
            !render::AppendTerrainViewDraws(bench.table, bench.materials.table, rows, block.View(),
                                            render::TerrainViewDrawMode::Surface, items, batched,
                                            editorView) ||
            items.Size() != 4 || !batched.IsEmpty()) {
            return false;
        }

        first = items[1].material;
        second = items[3].material;
        return true;
    };
    RenderMaterialId first;
    RenderMaterialId second;
    REQUIRE(baseOf(0.0f, true, first, second));
    CHECK(first == TwoSidedMaterialId && second == renderer_test::DrawMaterialId);
    REQUIRE(baseOf(1.0f, true, first, second));
    CHECK(first == MaskedMaterialId);
    REQUIRE(baseOf(4.0f, true, first, second));
    CHECK(first == MaskedMaterialId);
    REQUIRE(baseOf(0.0f, false, first, second));
    CHECK(first == renderer_test::DrawMaterialId);

    // 그림자는 늘 원래 머티리얼이다(불투명이라 머티리얼 없는 항목이다).
    Array<float> block(bench.allocator);
    REQUIRE(FillBlock(bench, 1.0f, block));
    Array<TerrainDrawItem> shadows(bench.allocator);
    Array<render::ShadowStaticCaster> casters(bench.allocator);
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, shadows, casters));
    REQUIRE(shadows.Size() == 2);
    CHECK(shadows[0].pass == MeshPass::ShadowDepth && shadows[1].pass == MeshPass::ShadowDepth);

    // 표시를 없애도 그림자 캐시 서명이 같다.
    REQUIRE(ApplyDisplay(bench, {Terrain(0), {}, {}}));
    Array<TerrainDrawItem> plainShadows(bench.allocator);
    Array<render::ShadowStaticCaster> plainCasters(bench.allocator);
    REQUIRE(render::AppendTerrainShadowDraws(bench.table, bench.materials.table, Cascade(1000.0),
                                             block.View(), true, plainShadows, plainCasters));
    REQUIRE((casters.Size() == 2 && plainCasters.Size() == 2));
    CHECK(casters[0] == plainCasters[0] && casters[1] == plainCasters[1]);

    // 받을 수 없는 머티리얼: 표시를 바꾸면 다시 한 번 알린다.
    const RenderMaterialId translucent[] = {TranslucentMaterialId};
    for (uint32 round = 1; round <= 2; ++round) {
        REQUIRE(ApplyDisplay(bench, {Terrain(0), translucent, {}}));
        for (uint32 draw = 0; draw < 2; ++draw) {
            REQUIRE(baseOf(0.0f, true, first, second));
            CHECK(first == renderer_test::DrawMaterialId);
        }

        CHECK(logs.Count(LogLevel::Error, RejectedDisplayTemplate) == round);
    }

    // Volume도 바탕으로 받지 않는다.
    const RenderMaterialId volume[] = {VolumeMaterialId};
    REQUIRE(ApplyDisplay(bench, {Terrain(0), volume, {}}));
    REQUIRE(baseOf(0.0f, true, first, second));
    CHECK(first == renderer_test::DrawMaterialId);
    CHECK(logs.Count(LogLevel::Error, RejectedDisplayTemplate) == 3);

    bench.materials.context.texture = render::RenderResourceState::Pending;
    bench.materials.table.SetContext(&bench.materials.context.context);
    CHECK(render::CountWaitingTerrainDisplays(bench.table, bench.materials.table, rows,
                                              block.View()) == 0);
    const RenderMaterialId waiting[] = {TextureMaterialId};
    const TerrainEditorOverlay waitingOverlays[] = {{TextureMaterialId}, {TranslucentMaterialId}};
    REQUIRE(ApplyDisplay(bench, {Terrain(0), waiting, waitingOverlays}));
    REQUIRE(FillBlock(bench, 0.0f, block));
    // 바탕 하나와 덧그리기 하나가 기다린다. 보이지 않는 행은 세지 않는다.
    CHECK(render::CountWaitingTerrainDisplays(bench.table, bench.materials.table, rows,
                                              block.View()) == 2);
    CHECK(render::CountWaitingTerrainDisplays(bench.table, bench.materials.table,
                                              Span<const uint32>(&rows[1], 1), block.View()) == 0);
    REQUIRE(ApplyDisplay(bench, {Terrain(0), waiting, {}}));
    REQUIRE(baseOf(0.0f, true, first, second));
    CHECK(first == renderer_test::DrawMaterialId);
    CHECK(logs.Count(LogLevel::Error, RejectedDisplayTemplate) == 3);
}

// 셰이더를 컴파일하는 표시 머티리얼은 Wait이고 알리지 않는다. 컴파일에 실패하면 그리지
// 않는다(Error는 머티리얼 테이블 몫이다).
TEST(Renderer_TerrainEditorDisplayCompiling) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}};
    REQUIRE(bench.Add(adds));
    const RenderMaterialId base[] = {TwoSidedMaterialId};
    const TerrainEditorOverlay overlays[] = {{TranslucentMaterialId}};
    REQUIRE(ApplyDisplay(bench, {Terrain(0), base, overlays}));
    const render::RenderTerrainEditorDisplays& displays = bench.table.EditorDisplays();
    const auto outcomes = [&](render::MaterialBundleState bundle,
                              render::MaterialBundleProvision provision,
                              TerrainMaterialOutcome expected) noexcept {
        bench.materials.context.bundle = bundle;
        bench.materials.context.provision = provision;
        bench.materials.table.SetContext(&bench.materials.context.context);
        return displays.ChooseBase(0, 0, bench.materials.table).outcome == expected &&
               displays.ChooseOverlay(0, 0, bench.materials.table).outcome == expected;
    };
    CHECK(outcomes(render::MaterialBundleState::Incomplete,
                   render::MaterialBundleProvision::Pending, TerrainMaterialOutcome::Wait));
    CHECK(outcomes(render::MaterialBundleState::Incomplete, render::MaterialBundleProvision::Failed,
                   TerrainMaterialOutcome::Skip));
    CHECK(outcomes(render::MaterialBundleState::Complete, render::MaterialBundleProvision::Unknown,
                   TerrainMaterialOutcome::Draw));
    CHECK(logs.Count(LogLevel::Error, RejectedDisplayTemplate) == 0);
}

// 덧그리기: 목록 순서대로 투명 항목이 행의 다른 항목 뒤에 붙고 정렬 뒤에도 그 순서다. 불투명은 받지
// 않는다. wireframe은 장치가 할 수 있을 때만 그리고 아니면 센다. 원래 머티리얼이 Volume인 행에도
// 그린다.
TEST(Renderer_TerrainEditorDisplayOverlays) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    const RenderMaterialId volume[] = {VolumeMaterialId};
    adds[1].desc.materials = volume;
    REQUIRE(bench.Add(adds));
    const TerrainEditorOverlay overlays[] = {{DistortionMaterialId, false},
                                             {renderer_test::DrawMaterialId, false},
                                             {TranslucentMaterialId, true},
                                             {TranslucentMaterialId, false}};
    const RenderTerrainEditorDisplayUpdate updates[] = {{Terrain(0), {}, overlays},
                                                        {Terrain(1), {}, overlays}};
    SceneChangeList changes;
    changes.terrainEditorDisplayUpdates = updates;
    REQUIRE(bench.Apply(changes));
    Array<float> block(bench.allocator);
    REQUIRE(FillBlock(bench, 2.0f, block));
    const uint32 rows[] = {0, 1};
    Array<TerrainDrawItem> batched(bench.allocator);
    auto skipped = render::AppendTerrainOverlayDraws(bench.table, bench.materials.table, rows,
                                                     block.View(), true, batched);
    REQUIRE(skipped);
    REQUIRE((skipped.Value() == 0 && batched.Size() == 6));
    for (uint32 row = 0; row < 2; ++row) {
        const usize at = row * 3;
        CHECK(SameItem(batched[at], row, MeshPass::Translucent, DistortionMaterialId,
                       graphics::CullMode::Back));
        CHECK(batched[at + 1].material == TranslucentMaterialId && batched[at + 1].wireframe);
        CHECK(batched[at + 2].material == TranslucentMaterialId && !batched[at + 2].wireframe);
        CHECK(batched[at].lod == 2 && batched[at + 2].lod == 2);
    }

    CHECK(logs.Count(LogLevel::Error, RejectedDisplayTemplate) == 2);

    // 카메라에서 먼 행이 먼저이고 행 안은 목록 순서다.
    const render::TerrainBatchSource source{&bench.table, batched.View(), 0};
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    REQUIRE(render::AppendTranslucentBatches(bench.scene, bench.gpu, {}, MeshPass::Translucent,
                                             Vec3d(-1000.0, 0.0, 0.0), 100, bench.allocator,
                                             indices, batches, nullptr, 0, nullptr, false, source));
    REQUIRE(batches.Size() == 6);
    CHECK(batches[0].terrainRow == 1 && batches[3].terrainRow == 0);
    for (uint32 at = 0; at < 6; at += 3) {
        CHECK(batches[at].material == DistortionMaterialId && !batches[at].terrainWireframe);
        CHECK(batches[at + 1].terrainWireframe && !batches[at + 2].terrainWireframe);
    }

    batched.Clear();
    skipped = render::AppendTerrainOverlayDraws(bench.table, bench.materials.table, rows,
                                                block.View(), false, batched);
    REQUIRE(skipped);
    CHECK((skipped.Value() == 2 && batched.Size() == 4));
}

// 사용자 수: 표시가 머티리얼을 잡고, 표시를 바꾸거나 없애거나 지형을 빼면 놓는다. 모르는 지형, null
// 머티리얼, 없는 머티리얼은 계약 위반이고 앞 표시가 남는다. 지형 제거와 그 표시가 한 packet에
// 있으면 표시를 버린다.
TEST(Renderer_TerrainEditorDisplayUsers) {
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    DrawBench bench;
    REQUIRE(bench.ready);
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    REQUIRE(bench.Add(adds));
    const render::RenderMaterialTable& materials = bench.materials.table;
    const RenderMaterialId base[] = {TwoSidedMaterialId};
    const TerrainEditorOverlay overlays[] = {{TranslucentMaterialId}, {TranslucentMaterialId}};
    REQUIRE(ApplyDisplay(bench, {Terrain(0), base, overlays}));
    CHECK(materials.UserCount(TwoSidedMaterialId) == 1 &&
          materials.UserCount(TranslucentMaterialId) == 2);

    const TerrainEditorOverlay unknown[] = {{RenderMaterialId{SlotHandle{900, 1}}}};
    const TerrainEditorOverlay null[] = {{}};
    const uint64 violations = bench.table.ContractViolations();
    REQUIRE(ApplyDisplay(bench, {Terrain(0), {}, unknown}));
    REQUIRE(ApplyDisplay(bench, {Terrain(0), {}, null}));
    REQUIRE(ApplyDisplay(bench, {Terrain(5), base, {}}));
    CHECK(bench.table.ContractViolations() == violations + 3);
    CHECK(materials.UserCount(TwoSidedMaterialId) == 1);

    REQUIRE(ApplyDisplay(bench, {Terrain(0), base, {}}));
    CHECK(materials.UserCount(TwoSidedMaterialId) == 1 &&
          materials.UserCount(TranslucentMaterialId) == 0);
    REQUIRE(ApplyDisplay(bench, {Terrain(1), base, {}}));
    CHECK(materials.UserCount(TwoSidedMaterialId) == 2);
    REQUIRE(ApplyDisplay(bench, {Terrain(1), {}, {}}));
    CHECK(materials.UserCount(TwoSidedMaterialId) == 1 &&
          bench.table.EditorDisplays().Count() == 1);

    const RenderTerrainId removed[] = {Terrain(0)};
    const RenderTerrainEditorDisplayUpdate late[] = {{Terrain(0), base, overlays}};
    SceneChangeList changes;
    changes.terrainRemoves = removed;
    changes.terrainEditorDisplayUpdates = late;
    const uint64 beforeLate = bench.table.ContractViolations();
    REQUIRE(bench.Apply(changes));
    CHECK(bench.table.ContractViolations() == beforeLate + 1);
    CHECK(materials.UserCount(TwoSidedMaterialId) == 0 &&
          materials.UserCount(TranslucentMaterialId) == 0 &&
          bench.table.EditorDisplays().Count() == 0);
}

// 렌더러: editor view만 표시를 그린다. Wireframe view에서도 덧그리기는 투명 묶음으로 남는다.
// Lightmap Density view에는 바탕도 덧그리기도 없다(Ignis 14.19.3절).
// wireframe 채우기가 없는 장치에서는 그 덧그리기만 빠지고 Warning은 한 번이다.
TEST(Renderer_TerrainEditorDisplayViews) {
    constexpr const char* NoWireframeTemplate =
        "Terrain editor wireframe overlays need DeviceFeatures::wireframeFill; they are not drawn";
    DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial material(allocator, {});
    renderer_test::TestMaterial twoSided(allocator, DrawBench::TwoSidedOptions());
    renderer_test::TestMaterial translucent(allocator, DrawBench::TranslucentOptions());
    REQUIRE((material.ready && twoSided.ready && translucent.ready));
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()},
        {TwoSidedMaterialId, twoSided.Desc()},
        {TranslucentMaterialId, translucent.Desc()}};
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(600.0)}};
    const RenderMaterialId base[] = {TwoSidedMaterialId};
    const TerrainEditorOverlay overlays[] = {{TranslucentMaterialId},
                                             {TranslucentMaterialId, true}};
    const RenderTerrainEditorDisplayUpdate displays[] = {{Terrain(0), base, overlays}};
    render::ViewDesc views[4];
    for (uint32 index = 0; index < 4; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].horizontalFov = math::HalfPi<double>;
        views[index].nearPlane = 10.0;
        views[index].renderSize = IntVec2(64, 64);
        views[index].bufferSize = IntVec2(64, 64);
        views[index].editorView = index != 0;
    }

    views[2].viewMode = render::RenderViewMode::Wireframe;
    views[3].viewMode = render::RenderViewMode::LightmapDensity;
    renderer.SetWireframeFill(true);
    renderer.SetLightmapDensityShaders(true);
    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = views;
    packet.changes.materialAdds = materialAdds;
    packet.changes.terrainAdds = adds;
    packet.changes.terrainEditorDisplayUpdates = displays;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 4);
    const render::RenderViewResult& game = renderer.Views()[0];
    REQUIRE(game.terrainDraws.Size() == 2);
    CHECK(game.terrainDraws[1].material == renderer_test::DrawMaterialId &&
          game.translucentBatches.IsEmpty());
    const render::RenderViewResult& editor = renderer.Views()[1];
    REQUIRE((editor.terrainDraws.Size() == 2 && editor.translucentBatches.Size() == 2));
    CHECK(editor.terrainDraws[1].material == TwoSidedMaterialId);
    CHECK(!editor.translucentBatches[0].terrainWireframe &&
          editor.translucentBatches[1].terrainWireframe &&
          editor.translucentBatches[0].terrainLodBlock == 1);
    const render::RenderViewResult& wire = renderer.Views()[2];
    REQUIRE((wire.terrainDraws.Size() == 1 && wire.translucentBatches.Size() == 2));
    CHECK(wire.terrainDraws[0].pass == MeshPass::Wireframe);
    const render::RenderViewResult& density = renderer.Views()[3];
    REQUIRE((density.terrainDraws.Size() == 1 && density.translucentBatches.IsEmpty()));
    CHECK(density.terrainDraws[0].pass == MeshPass::LightmapDensity &&
          density.terrainDraws[0].material.IsNull() &&
          density.terrainDraws[0].cull == graphics::CullMode::Back);

    renderer.SetWireframeFill(false);
    render::RendererFramePacket next;
    next.scene = Scene;
    next.views = Span<const render::ViewDesc>(views, 2);
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
        CHECK(renderer.Views()[1].translucentBatches.Size() == 1);
    }

    CHECK(logs.Count(LogLevel::Warning, NoWireframeTemplate) == 1);
}

} // namespace terrain_editor_display_tests_file
