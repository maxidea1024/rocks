#include "PolyteSceneBench.h"
#include "TerrainDrawBench.h"

#include <Base/InitializerList.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/Renderer.h>
#include <Renderer/VoxelConeTracing.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 렌더러가 view와 그림자마다 지형 묶음을 heightmap과 Polyte 메시 가운데 하나로만 그리는
// 시험이다(Docs/Design/Terrain 16.6절).
using namespace rocks;
using namespace rocks::render;

namespace renderer_terrain_polyte_tests_file {

using polyte_scene_test::BuildPolyteSphere;
using polyte_streaming_test::PageSource;
using polyte_streaming_test::StreamedMesh;
using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using terrain_draw_bench::Terrain;
using terrain_draw_bench::TerrainAt;

constexpr RenderSceneId Scene{12, 1, 0};
constexpr uint32 FrameSlots = 2;
constexpr double GroupX = 600.0;

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.color = Vec3d(1.0, 1.0, 1.0);
    light.castShadows = true;
    return light;
}

RenderLightDesc PointLight() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Point;
    light.position = Vec3d(GroupX, 0.0, 300.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.color = Vec3d(1.0, 1.0, 1.0);
    light.attenuationRadius = 1500.0;
    light.castShadows = true;
    return light;
}

ViewDesc ViewOf(uint32 index, RenderPath path) noexcept {
    ViewDesc view;
    view.id = ViewId{SlotHandle{index, 1}};
    view.horizontalFov = math::HalfPi<double>;
    view.nearPlane = 10.0;
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    view.renderPath = path;
    return view;
}

// 그림자 view들이 드리우는 것이다.
struct Casters {
    // 메시를 Polyte로 드리우는 view 수다.
    uint32 polyteViews = 0;
    // 메시가 있는 묶음의 지형을 heightmap으로 드리우는 view 수다.
    uint32 terrainViews = 0;
};

// 메시 0이 지형 0과 1을 대신하고 지형 2에는 메시가 없는 장면이다.
struct RendererBench {
    RendererBench() noexcept
        : scheduler(allocator), polyte(allocator), source(allocator, polyte), mesh(50.0),
          material(allocator, {}), renderer(allocator, RendererDesc{&scheduler, FrameSlots}) {
        BuildPolyteSphere(polyte);
        renderer.SetMaterialContext(&context.context);
        // 아니면 Wireframe view가 Lit으로 바뀐다.
        renderer.SetWireframeFill(true);
        PolyteCaps caps;
        caps.supported = true;
        caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
        renderer.SetPolyteCaps(caps);
        desc = polyte.Desc(&source);
        mesh.desc.polyte = &desc;
        ready = material.ready;
    }

    // 렌더러의 소멸자는 진행 읽기의 complete를 기다린다.
    ~RendererBench() {
        source.CompleteAll();
    }

    bool Start(Span<const ViewDesc> views) noexcept {
        const RenderMeshAdd meshes[] = {{BoxMeshId(), mesh.desc}};
        const RenderMaterialAdd materials[] = {{DrawMaterialId, material.Desc()}};
        const RenderInstanceAdd instances[] = {
            renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(GroupX),
                                         PlainInstanceFlags | RenderInstancePolyteOnly)};
        RenderTerrainAdd terrain[] = {{Terrain(0), TerrainAt(GroupX, 0.0)},
                                      {Terrain(1), TerrainAt(GroupX, 200.0)},
                                      {Terrain(2), TerrainAt(GroupX, -200.0)}};
        terrain[0].desc.polyteInstance = InstanceId(0);
        terrain[1].desc.polyteInstance = InstanceId(0);
        const RenderLightAdd lights[] = {{RenderLightId{SlotHandle{0, 1}}, Sun()},
                                         {RenderLightId{SlotHandle{1, 1}}, PointLight()}};
        SceneChangeList changes;
        changes.meshAdds = meshes;
        changes.materialAdds = materials;
        changes.adds = instances;
        changes.terrainAdds = terrain;
        changes.lightAdds = lights;
        return Frame(views, changes);
    }

    bool Frame(Span<const ViewDesc> views, const SceneChangeList& changes = {}) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.views = views;
        packet.changes = changes;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    // view가 묶음을 usesPolyte가 말하는 한 가지로만 그리는가다.
    bool Draws(usize view, bool usesPolyte) const noexcept {
        const RenderViewResult& result = renderer.Views()[view];
        const usize instances = usesPolyte ? 1 : 0;
        const usize terrain = usesPolyte ? 1 : 3;
        bool matches = result.visibleRows.Size() == instances &&
                       result.polyte.candidates.Size() == instances &&
                       result.MeshRows().rows.IsEmpty() && result.batches.IsEmpty() &&
                       result.baseBatches.IsEmpty() && result.visibleTerrain.Size() == terrain &&
                       result.terrainDraws.Size() == 2 * terrain &&
                       result.terrainCullRows.Size() == terrain;
        for (const TerrainDrawItem& item : result.terrainDraws) {
            matches = matches && (!usesPolyte || item.row == 2);
        }

        return matches;
    }

    Casters CastersOf(ShadowViewKind kind) const noexcept {
        Casters found;
        const ShadowFrame& shadows = renderer.Shadows();
        for (usize index = 0; index < shadows.ranges.Size(); ++index) {
            if (shadows.views[index].kind != kind) {
                continue;
            }

            const ShadowViewBatches& range = shadows.ranges[index];
            const bool polyteCaster = range.polyteCount != 0;
            bool terrainCaster = false;
            for (uint32 draw = 0; draw < range.terrainCount; ++draw) {
                terrainCaster =
                    terrainCaster || shadows.terrainDraws[range.terrainOffset + draw].row < 2;
            }

            found.polyteViews += polyteCaster ? 1u : 0u;
            found.terrainViews += terrainCaster ? 1u : 0u;
        }

        return found;
    }

    // 정적 caster 서명에 row가 있는가다.
    bool HasSignature(uint32 row) const noexcept {
        for (const ShadowStaticCaster& caster : renderer.Shadows().staticCasters) {
            if (caster.row == row) {
                return true;
            }
        }

        return false;
    }

    // 그림자가 묶음을 usesPolyte가 말하는 한 가지로만 드리우고 서명도 그런가다.
    bool Casts(bool usesPolyte) const noexcept {
        bool matches = renderer.Shadows().batches.IsEmpty() && HasSignature(0) == usesPolyte &&
                       HasSignature(TerrainShadowCasterRowBit) != usesPolyte &&
                       HasSignature(TerrainShadowCasterRowBit | 2u);
        for (const ShadowViewKind kind : {ShadowViewKind::Cascade, ShadowViewKind::PointFace}) {
            const Casters casters = CastersOf(kind);
            matches = matches && (casters.polyteViews != 0) == usesPolyte &&
                      (casters.terrainViews != 0) != usesPolyte;
        }

        return matches;
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    StreamedMesh polyte;
    PageSource source;
    BoxMesh mesh;
    renderer_test::TestMaterial material;
    RenderMeshPolyteDesc desc;
    Renderer renderer;
    bool ready = false;
};

// Deferred view는 메시를, Forward+와 Wireframe view는 heightmap을 그린다. 같은 프레임의 view끼리도
// 따로 정한다.
TEST(RendererTerrainPolyte_EachViewDrawsOne) {
    RendererBench bench;
    ViewDesc views[] = {ViewOf(0, RenderPath::Deferred), ViewOf(1, RenderPath::ForwardPlus),
                        ViewOf(2, RenderPath::Deferred)};
    views[2].viewMode = RenderViewMode::Wireframe;
    REQUIRE(bench.ready && bench.Start(views) && bench.Frame(views));
    REQUIRE(bench.renderer.Views().Size() == 3);
    CHECK(bench.Draws(0, true));
    CHECK(bench.Draws(1, false));
    const RenderViewResult& wireframe = bench.renderer.Views()[2];
    CHECK(wireframe.visibleRows.IsEmpty() && wireframe.wireframeBatches.IsEmpty());
    CHECK(wireframe.visibleTerrain.Size() == 3 && wireframe.terrainDraws.Size() == 3);
}

// 그림자도 하나만 드리운다. 판정이 바뀌면 정적 caster 서명이 바뀌어 캐시가 다시 그린다. Polyte를
// 쓰지 않는 그림자 view(상한을 넘은 view도 같다)는 heightmap이다.
TEST(RendererTerrainPolyte_EachShadowCastsOne) {
    RendererBench bench;
    const ViewDesc deferred[] = {ViewOf(0, RenderPath::Deferred)};
    const ViewDesc forward[] = {ViewOf(0, RenderPath::ForwardPlus)};
    REQUIRE(bench.ready && bench.Start(deferred) && bench.Frame(deferred));
    CHECK(bench.Draws(0, true) && bench.Casts(true));
    REQUIRE(bench.Frame(forward));
    CHECK(bench.Draws(0, false) && bench.Casts(false));

    TerrainRenderSettings settings;
    settings.renderPolyte = false;
    bench.renderer.SetTerrainSettings(settings);
    REQUIRE(bench.Frame(deferred));
    CHECK(bench.Draws(0, false) && bench.Casts(false));
    bench.renderer.SetTerrainSettings(TerrainRenderSettings());
    REQUIRE(bench.Frame(deferred));
    CHECK(bench.Draws(0, true) && bench.Casts(true));
}

// 편집 표시를 주고 없애는 것, 메시를 지우는 것이 그 프레임에 바로 반영된다.
TEST(RendererTerrainPolyte_SwitchesInTheSameFrame) {
    RendererBench bench;
    const ViewDesc views[] = {ViewOf(0, RenderPath::Deferred)};
    REQUIRE(bench.ready && bench.Start(views) && bench.Frame(views));
    CHECK(bench.Draws(0, true) && bench.Casts(true));
    const RenderMaterialId base[] = {DrawMaterialId};
    RenderTerrainEditorDisplayUpdate display{Terrain(1), base, {}};
    SceneChangeList changes;
    changes.terrainEditorDisplayUpdates = Span<const RenderTerrainEditorDisplayUpdate>(&display, 1);
    REQUIRE(bench.Frame(views, changes));
    CHECK(bench.Draws(0, false) && bench.Casts(false));
    display.baseMaterials = {};
    REQUIRE(bench.Frame(views, changes));
    CHECK(bench.Draws(0, true) && bench.Casts(true));

    const RenderInstanceId removed[] = {InstanceId(0)};
    SceneChangeList removes;
    removes.removes = removed;
    REQUIRE(bench.Frame(views, removes));
    CHECK(bench.Draws(0, false) && bench.Casts(false));
}

// 지형 그림자를 끄면 메시도 드리우지 않는다. 화면은 그대로다.
TEST(RendererTerrainPolyte_DisabledTerrainShadowsCastNeither) {
    RendererBench bench;
    const ViewDesc views[] = {ViewOf(0, RenderPath::Deferred)};
    TerrainRenderSettings settings;
    settings.allowShadows = false;
    bench.renderer.SetTerrainSettings(settings);
    REQUIRE(bench.ready && bench.Start(views) && bench.Frame(views));
    CHECK(bench.Draws(0, true) && !bench.HasSignature(0));
    for (const ShadowViewKind kind : {ShadowViewKind::Cascade, ShadowViewKind::PointFace}) {
        const Casters casters = bench.CastersOf(kind);
        CHECK(casters.polyteViews == 0 && casters.terrainViews == 0);
    }
}

// 물체별 그림자를 켠 메시는 지형을 대신하지 않고 물체별 그림자도 만들지 않는다.
TEST(RendererTerrainPolyte_InstancesHaveNoObjectShadow) {
    RendererBench bench;
    ViewDesc views[] = {ViewOf(0, RenderPath::Deferred)};
    // 화면에서 작은 물체는 물체별 그림자 해상도가 0이라 view가 생기지 않는다.
    views[0].renderSize = IntVec2(1024, 1024);
    views[0].bufferSize = views[0].renderSize;
    REQUIRE(bench.ready && bench.Start(views) && bench.Frame(views));
    const auto objectViews = [&]() noexcept {
        uint32 count = 0;
        for (const ShadowViewSetup& setup : bench.renderer.Shadows().views) {
            count += setup.kind == ShadowViewKind::Object ? 1u : 0u;
        }

        return count;
    };
    RenderInstanceFlagsUpdate update{InstanceId(0),
                                     PlainInstanceFlags | RenderInstanceCastInsetShadow};
    SceneChangeList changes;
    changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
    REQUIRE(bench.Frame(views, changes));
    CHECK(objectViews() != 0);
    update.flags |= RenderInstancePolyteOnly;
    REQUIRE(bench.Frame(views, changes));
    CHECK(objectViews() == 0 && bench.Draws(0, false) && bench.Casts(false));
}

// 에디터 view는 화면에 메시를 그려도 집기와 선택 외곽선에는 component를 그린다.
TEST(RendererTerrainPolyte_EditorPicksComponents) {
    RendererBench bench;
    ViewDesc views[] = {ViewOf(0, RenderPath::Deferred)};
    views[0].editorView = true;
    REQUIRE(bench.ready && bench.Start(views) && bench.Frame(views));
    const RenderTerrainEditorFlagsUpdate selected[] = {{Terrain(1), RenderInstanceEditorSelected}};
    const RenderInstanceFlagsUpdate mesh{InstanceId(0), PlainInstanceFlags |
                                                            RenderInstancePolyteOnly |
                                                            RenderInstanceEditorSelected};
    EditorPickRequest pick;
    pick.view = views[0].id;
    pick.request = 1;
    pick.kind = EditorPickKind::Point;
    pick.point = IntVec2(32, 32);
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = views;
    packet.editorPicks = Span<const EditorPickRequest>(&pick, 1);
    packet.changes.terrainEditorFlagUpdates = selected;
    packet.changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&mesh, 1);
    REQUIRE(bench.renderer.ApplyFrame(packet, bench.renderer.FrameNumber() + 1));
    CHECK(bench.Draws(0, true));
    const RenderViewResult& result = bench.renderer.Views()[0];
    REQUIRE(result.editorHitProxy && result.editorSelection);
    REQUIRE(result.hitProxyBatches.Size() == 3 && result.selectionBatches.Size() == 1);
    for (usize row = 0; row < 3; ++row) {
        CHECK(result.hitProxyBatches[row].terrainRow == row);
    }

    CHECK(result.selectionBatches[0].terrainRow == 1);
    CHECK(!result.polyteLists.Has(PolyteListUse::HitProxy) &&
          !result.polyteLists.Has(PolyteListUse::EditorSelection));
}

// 메시만 바꾸는 갱신은 그 프레임에 반영되고 지형 값의 번호를 올리지 않는다.
TEST(RendererTerrainPolyte_LinkUpdatesApplyInTheSameFrame) {
    RendererBench bench;
    const ViewDesc views[] = {ViewOf(0, RenderPath::Deferred)};
    REQUIRE(bench.ready && bench.Start(views) && bench.Frame(views));
    CHECK(bench.Draws(0, true));
    const RenderTerrainTable& terrains = bench.renderer.FindScene(Scene)->Terrains();
    const uint64 revision = terrains.Revision(0);
    RenderTerrainPolyteUpdate updates[] = {
        {Terrain(0), {}}, {Terrain(1), {}}, {Terrain(1, 9), InstanceId(0)}};
    SceneChangeList changes;
    changes.terrainPolyteUpdates = updates;
    CHECK(HasSceneChanges(changes));
    REQUIRE(bench.Frame(views, changes));
    CHECK(bench.Draws(0, false) && bench.Casts(false));

    // 새 인스턴스의 추가, 옛 인스턴스의 제거와 한 packet에 간다.
    const RenderInstanceId removed[] = {InstanceId(0)};
    RenderInstanceAdd added = renderer_test::InstanceAddOf(
        0, renderer_test::TranslationOf(GroupX), PlainInstanceFlags | RenderInstancePolyteOnly);
    added.id = InstanceId(0, 2);
    updates[0].instance = added.id;
    updates[1].instance = added.id;
    changes.terrainPolyteUpdates = Span<const RenderTerrainPolyteUpdate>(updates, 2);
    changes.removes = removed;
    changes.adds = Span<const RenderInstanceAdd>(&added, 1);
    REQUIRE(bench.Frame(views, changes));
    CHECK(bench.Draws(0, true) && bench.Casts(true));
    CHECK(terrains.Revision(0) == revision);
}

// voxel 태양 그림자의 지형은 voxel과 같은 heightmap이고, 화면과 cascade는 메시다.
TEST(RendererTerrainPolyte_VoxelSunUsesTheHeightmap) {
    RendererBench bench;
    IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = true;
    bench.renderer.SetIndirectLightingCaps(caps);
    VoxelConeTracingSettings voxels;
    voxels.sunShadowMap = true;
    bench.renderer.SetVoxelConeTracingSettings(voxels);
    ViewDesc views[] = {ViewOf(0, RenderPath::Deferred)};
    views[0].post.dynamicGlobalIlluminationMethod = DynamicGiMethod::VoxelConeTracing;
    REQUIRE(bench.ready && bench.Start(views) && bench.Frame(views));
    CHECK(bench.Draws(0, true));
    const Casters sun = bench.CastersOf(ShadowViewKind::VoxelSun);
    CHECK(sun.terrainViews != 0 && sun.polyteViews == 0);
    const Casters cascades = bench.CastersOf(ShadowViewKind::Cascade);
    CHECK(cascades.polyteViews != 0 && cascades.terrainViews == 0);
}

} // namespace renderer_terrain_polyte_tests_file
