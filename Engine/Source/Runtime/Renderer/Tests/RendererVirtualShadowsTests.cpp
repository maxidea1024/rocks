#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"
#include "TerrainDrawBench.h"
#include "VirtualShadowRendererBench.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/StaticShadowCaps.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 렌더러가 가상 그림자로 읽을 화면과 광원을 고르는 시험이다(Docs/Design/VirtualShadows 8.2절): 고른
// 광원이 그림자 atlas에서 빠지는가, 나머지 화면과 광원은 그대로인가, 광원 자료에 적는 값, 물체별
// 그림자, 작은 광원, 광선 추적 그림자, 할당 실패.
using namespace rocks;

namespace renderer_virtual_shadows_tests_file {

using namespace virtual_shadow_renderer_bench;

// Deferred 화면 하나는 그림자 광원 셋을 모두 가상 그림자로 읽는다. atlas에는 아무것도 없다.
TEST(RendererVirtualShadows_DeferredViewReadsEveryLight) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.renderer.Shadows().views.IsEmpty());
    CHECK(bench.renderer.Shadows().droppedLocal == 0u);
    const RendererVirtualShadows& shadows = bench.Virtual();
    REQUIRE(shadows.Maps() != nullptr && shadows.ViewCount() == 1u);
    CHECK(shadows.NumberOf(0) == 0u && shadows.NumberOf(1) == NoVirtualShadow);
    const render::VirtualShadowMapList& maps = *shadows.Maps();
    CHECK(maps.MapCount(shadows.LightOf(SpotRow, 0)) == 1u);
    CHECK(maps.MapCount(shadows.LightOf(PointRow, 0)) == render::ShadowPointFaceCount);
    CHECK(maps.MapCount(shadows.LightOf(SunRow, 0)) ==
          static_cast<uint32>(shadows.Settings().lastClipmapLevel -
                              shadows.Settings().firstClipmapLevel + 1));
    for (uint32 row = 0; row < LightCount; ++row) {
        CHECK(bench.ReadsVirtual(0, row));
        CHECK(bench.ShadowValue(0, row) < 0.0f);
        CHECK(shadows.FadeOf(shadows.LightOf(row, 0)) == 1.0f);
    }

    // 물체 셋이 화면의 그리기에 들고, 안개가 읽을 거친 페이지가 있다.
    const render::VirtualShadowViewFrame& view = shadows.View(0);
    CHECK(view.viewIndex == 0u);
    CHECK(!view.draws.Draws().IsEmpty() && !view.marks.IsEmpty());
    // Polyte 메시가 없다.
    CHECK(view.polyteLights.IsEmpty() && view.polyteBins.IsEmpty());
}

// 화면마다 정한다. Forward+ 화면은 atlas를, Deferred 화면은 가상 그림자를 읽는다.
TEST(RendererVirtualShadows_ViewsChooseSeparately) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    bench.views[0].renderPath = RenderPath::ForwardPlus;
    REQUIRE(bench.surface.ready && bench.Start());
    for (const render::ShadowViewSetup& setup : bench.renderer.Shadows().views) {
        CHECK(setup.kind != ShadowViewKind::Cascade || setup.viewIndex == 0u);
    }

    CHECK(bench.AtlasViews(ShadowViewKind::Cascade, SunRow) == 4u);
    CHECK(bench.AtlasViews(ShadowViewKind::Spot, SpotRow) == 1u);
    CHECK(bench.AtlasViews(ShadowViewKind::PointFace, PointRow) == render::ShadowPointFaceCount);
    REQUIRE(bench.Virtual().ViewCount() == 1u && bench.Virtual().View(0).viewIndex == 1u);
    CHECK(bench.ShadowValue(0, SunRow) == 4.0f && bench.ShadowValue(0, SpotRow) == 1.0f);
    for (uint32 row = 0; row < LightCount; ++row) {
        CHECK(bench.Virtual().LightOf(row, 0) == NoVirtualShadow);
        CHECK(bench.ReadsVirtual(1, row));
    }
}

// 두 화면이 지역 광원의 맵을 함께 쓰고, 해의 맵은 화면마다 따로 갖는다.
TEST(RendererVirtualShadows_ViewsShareLocalLights) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    REQUIRE(bench.surface.ready && bench.Start());
    const RendererVirtualShadows& shadows = bench.Virtual();
    REQUIRE(shadows.Maps() != nullptr && shadows.ViewCount() == 2u);
    CHECK(bench.renderer.Shadows().views.IsEmpty());
    CHECK(shadows.LightOf(SpotRow, 0) == shadows.LightOf(SpotRow, 1));
    CHECK(shadows.LightOf(PointRow, 0) == shadows.LightOf(PointRow, 1));
    CHECK(shadows.LightOf(SunRow, 0) != shadows.LightOf(SunRow, 1));
    for (usize view = 0; view < 2; ++view) {
        CHECK(shadows.View(view).viewIndex == view && !shadows.View(view).draws.Draws().IsEmpty());
        for (uint32 row = 0; row < LightCount; ++row) {
            CHECK(bench.ReadsVirtual(view, row));
        }
    }
}

// 직접광을 그리지 않는 화면과 보기 모드 화면은 읽지 않는다.
TEST(RendererVirtualShadows_ViewsWithoutDirectLightingUseTheAtlas) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.views[0].viewMode = RenderViewMode::Reflections;
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.Virtual().Maps() == nullptr && bench.Virtual().ViewCount() == 0u);
    bench.views[0].viewMode = RenderViewMode::Lit;
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().ViewCount() == 1u);
}

// 구운 그림자 mask를 읽는 광원은 atlas에 남는다.
TEST(RendererVirtualShadows_MaskedLightsStayInTheAtlas) {
    SystemAllocator allocator;
    Bench bench(allocator);
    MakeStationary(bench.lights[SpotRow]);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, true});
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.Virtual().LightOf(SpotRow, 0) == NoVirtualShadow);
    CHECK(bench.AtlasViews(ShadowViewKind::Spot, SpotRow) >= 1u);
    CHECK(bench.ShadowValue(0, SpotRow) >= 1.0f);
    CHECK(bench.ReadsVirtual(0, SunRow) && bench.ReadsVirtual(0, PointRow));
}

// 그림자를 드리우지 않는 광원은 맵이 없다.
TEST(RendererVirtualShadows_LightsWithoutShadowsHaveNoMap) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.lights[PointRow].castShadows = false;
    bench.lights[SunRow].castShadows = false;
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.Virtual().LightOf(PointRow, 0) == NoVirtualShadow);
    CHECK(bench.Virtual().LightOf(SunRow, 0) == NoVirtualShadow);
    CHECK(bench.ShadowValue(0, PointRow) == 0.0f && bench.ShadowValue(0, SunRow) == 0.0f);
    CHECK(bench.ReadsVirtual(0, SpotRow));
}

// 해를 가상 그림자로 읽으면 물체별 그림자는 자기에게만 드리우는 물체만 만든다. 그 물체는 가상
// 그림자에 그리지 않는다.
TEST(RendererVirtualShadows_KeepsSelfShadows) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.flags[1] = render::RenderInstanceCastInsetShadow;
    bench.flags[2] = render::RenderInstanceSelfShadowOnly;
    REQUIRE(bench.surface.ready && bench.Start());
    const render::ShadowFrame& frame = bench.renderer.Shadows();
    REQUIRE(frame.views.Size() == 1u);
    CHECK(frame.views[0].kind == ShadowViewKind::Object && frame.views[0].casterRow == 2u);
    CHECK(frame.views[0].selfShadowOnly && frame.views[0].placed);
    CHECK(bench.ReadsVirtual(0, SunRow));
    shader::ShaderFloat4 objects{};
    REQUIRE(bench.Cell(0, SunRow, 8, objects));
    CHECK(objects.x == 1.0f);

    // 두 물체(0과 1)만 그린다.
    const Span<const render::ShadowRowDraws> rows = bench.Virtual().View(0).draws.Rows();
    REQUIRE(rows.Size() == 2u);
    CHECK(rows[0].row == 0u && rows[1].row == 1u);
}

// Forward+ 화면이 함께 있으면 그 화면이 쓸 inset 그림자도 만들되, 가상 화면의 자료에는 자기에게만
// 드리우는 것만 적는다.
TEST(RendererVirtualShadows_InsetShadowsAreForAtlasViews) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    bench.views[0].renderPath = RenderPath::ForwardPlus;
    bench.flags[1] = render::RenderInstanceCastInsetShadow;
    bench.flags[2] = render::RenderInstanceSelfShadowOnly;
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.AtlasViews(ShadowViewKind::Object, SunRow) == 2u);
    shader::ShaderFloat4 atlas{};
    shader::ShaderFloat4 paged{};
    REQUIRE(bench.Cell(0, SunRow, 8, atlas) && bench.Cell(1, SunRow, 8, paged));
    CHECK(atlas.x == 2.0f && paged.x == 1.0f);
}

// 화면에서 작은 광원은 atlas와 같은 크기에서 옅어지다 사라진다.
TEST(RendererVirtualShadows_SmallLightsFade) {
    bool faded = false;
    bool gone = false;
    float last = 1.0f;
    for (double radius = 1500.0; radius > 1.0; radius *= 0.8) {
        SystemAllocator allocator;
        Bench bench(allocator);
        bench.lights[PointRow].position = Vec3d(1000.0, 0.0, 0.0);
        bench.lights[PointRow].attenuationRadius = radius;
        REQUIRE(bench.surface.ready && bench.Start());
        const uint32 light = bench.Virtual().LightOf(PointRow, 0);
        CHECK(!gone || light == NoVirtualShadow);
        CHECK(bench.AtlasViews(ShadowViewKind::PointFace, PointRow) == 0u);
        if (light == NoVirtualShadow) {
            gone = true;
            CHECK(bench.ShadowValue(0, PointRow) == 0.0f);
            continue;
        }

        const float fade = bench.Virtual().FadeOf(light);
        shader::ShaderFloat4 cell{};
        REQUIRE(bench.Cell(0, PointRow, render::ForwardLightShadowRow, cell));
        CHECK(cell.z == fade && fade > 0.0f && fade <= last);
        faded = faded || fade < 1.0f;
        last = fade;
    }

    CHECK(faded && gone);
}

// 광선으로 그림자를 구하는 광원도 맵을 갖는다(안개와 반투명이 읽는다). 화소로는 요청하지 않는다.
TEST(RendererVirtualShadows_RayTracedLightsKeepCoarsePages) {
    SystemAllocator allocator;
    Bench bench(allocator);
    render::RaySceneCaps caps;
    caps.supported = true;
    bench.renderer.SetRaySceneCaps(caps);
    bench.settings.rayScene.enabled = true;
    bench.renderer.SetSystemSettings(bench.settings);
    bench.lights[SpotRow].rayShadow = render::RenderRayShadowMode::Enabled;
    REQUIRE(bench.surface.ready && bench.Start());
    REQUIRE(bench.renderer.Views()[0].rayShadows.Size() == 1u);
    const RendererVirtualShadows& shadows = bench.Virtual();
    REQUIRE(shadows.Maps() != nullptr);
    CHECK(bench.ReadsVirtual(0, SpotRow));
    const auto isCoarse = [&](uint32 row) noexcept {
        const uint32 first = shadows.Maps()->FirstMap(shadows.LightOf(row, 0));
        return shadows.Maps()->Maps()[first].coarseOnly;
    };
    CHECK(isCoarse(SpotRow) && !isCoarse(PointRow) && !isCoarse(SunRow));
}

// 끄거나, 장치가 못 하거나, GPU 쪽이 실패하면 atlas로 돌아간다.
TEST(RendererVirtualShadows_FallsBackToTheAtlas) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    REQUIRE(bench.Virtual().Maps() != nullptr);
    const auto usesAtlas = [&]() noexcept {
        return bench.Virtual().Maps() == nullptr && bench.Virtual().ViewCount() == 0u &&
               bench.AtlasViews(ShadowViewKind::Cascade, SunRow) == 4u &&
               bench.ShadowValue(0, SpotRow) == 1.0f;
    };

    bench.settings.virtualShadows.enabled = false;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());

    bench.settings.virtualShadows.enabled = true;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(!usesAtlas());

    bench.renderer.SetVirtualShadowCaps({false});
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());
    // 쓸 수 없는 장치는 실패한 것이 아니다.
    CHECK(!bench.Virtual().HasFailed());
    bench.renderer.SetVirtualShadowCaps({true});

    bench.renderer.VirtualShadows().MarkUnavailable("test", "Unsupported");
    CHECK(bench.Virtual().HasFailed());
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());
    // 같은 설정은 실패를 지우지 않는다.
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());
    bench.renderer.VirtualShadows().MarkAvailable();
    CHECK(!bench.Virtual().HasFailed());
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() != nullptr);

    bench.renderer.VirtualShadows().MarkUnavailable("test", "Unsupported");
    bench.settings.virtualShadows.maxPages = 1024;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() != nullptr);

    // 그림자 품질 0은 가상 그림자도 끈다.
    bench.settings.shadows.quality = 0;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() == nullptr && bench.renderer.Shadows().views.IsEmpty());
    CHECK(bench.ShadowValue(0, SunRow) == 0.0f);
}

// 맵은 프레임 사이에 이어지고, 장면을 지우면 함께 없어진다.
TEST(RendererVirtualShadows_MapsLiveWithTheScene) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    const render::VirtualShadowMapList* const maps = bench.Virtual().Maps();
    REQUIRE(maps != nullptr);
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() == maps);
    // 카메라와 광원이 그대로라 맵의 번호도 그대로다.
    const Span<const render::VirtualShadowMapRemap> remaps = maps->Remaps();
    REQUIRE(remaps.Size() == maps->Maps().Size());
    for (uint32 map = 0; map < remaps.Size(); ++map) {
        CHECK(remaps[map].map == map && remaps[map].shift == IntVec2());
    }

    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(bench.Virtual().Maps() == nullptr && bench.Virtual().ViewCount() == 0u);
}

// 그리지 못한 묶음을 알리면 그 묶음을 쓰는 물체의 페이지를 다음 프레임이 버린다.
TEST(RendererVirtualShadows_UndrawnMeshesAreDrawnAgain) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start() && bench.Frame());
    RendererVirtualShadows& shadows = bench.renderer.VirtualShadows();
    REQUIRE(shadows.ViewCount() == 1u && shadows.Invalidations().IsEmpty());
    const usize count = shadows.View(0).draws.Draws().Size();
    REQUIRE(count != 0);
    REQUIRE(shadows.ReportUndrawnMeshes(0, {}));
    REQUIRE(bench.Frame() && shadows.Invalidations().IsEmpty());

    Array<uint32> draws(allocator);
    for (uint32 draw = 0; draw < count; ++draw) {
        REQUIRE(draws.TryPushBack(draw));
    }

    REQUIRE(shadows.ReportUndrawnMeshes(0, draws.View()));
    REQUIRE(bench.Frame() && !shadows.Invalidations().IsEmpty());
    REQUIRE(bench.Frame() && shadows.Invalidations().IsEmpty());

    // 결과가 없으면 무동작이다.
    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(shadows.ReportUndrawnMeshes(0, draws.View()));
}

// 시야각이나 설정이 바뀌어 WPO를 끄는 단계가 달라지면 그런 물체의 페이지를 버린다. 그런 물체가
// 없으면 버릴 것이 없다. 직교 화면은 단계로 끄지 않는다.
TEST(RendererVirtualShadows_WorldOffsetStopsFollowTheView) {
    for (uint32 stops = 0; stops < 2; ++stops) {
        SystemAllocator allocator;
        renderer_test::TestMaterialOptions options;
        options.usesWpo = true;
        options.maxWorldPositionOffset = 5.0f;
        Bench bench(allocator, options);
        bench.worldOffsetDisableDistance = stops != 0 ? 3000.0 : 0.0;
        REQUIRE(bench.surface.ready && bench.Start() && bench.Frame() && bench.Frame());
        const auto matches = [&bench]() noexcept {
            const render::RenderView& view = bench.renderer.Views()[0].view;
            const render::VirtualShadowSettings& settings = bench.Virtual().Settings();
            const double bias = render::VirtualShadowClipmapBias(
                render::VirtualShadowSettingBias(settings.directionalBias, 0.0, 1.0f),
                render::VirtualShadowScreenBias(view), 0.0);
            const bool orthographic = view.projection == render::ViewProjection::Orthographic;
            const int32 shift =
                render::VirtualShadowWorldOffsetShift(bias, settings.worldOffsetLodBias);
            bool same = true;
            for (const render::VirtualShadowMap& map : bench.Virtual().Maps()->Maps()) {
                same = same && map.worldOffsetRange ==
                                   (map.clipmap && !orthographic
                                        ? render::VirtualShadowWorldOffsetRange(map.level, shift)
                                        : 0.0);
            }

            return same;
        };
        REQUIRE(bench.Virtual().Maps() != nullptr);
        CHECK(matches() && bench.Virtual().Invalidations().IsEmpty());
        bench.views[0].horizontalFov = math::HalfPi<double> * 0.25;
        REQUIRE(bench.Frame());
        CHECK(matches() && bench.Virtual().Invalidations().IsEmpty() == (stops == 0));
        REQUIRE(bench.Frame());
        CHECK(bench.Virtual().Invalidations().IsEmpty());
        bench.settings.virtualShadows.worldOffsetLodBias = 1;
        bench.renderer.SetSystemSettings(bench.settings);
        REQUIRE(bench.Frame());
        CHECK(bench.Virtual().Settings().worldOffsetLodBias == 1);
        CHECK(matches() && bench.Virtual().Invalidations().IsEmpty() == (stops == 0));
        REQUIRE(bench.Frame());
        CHECK(bench.Virtual().Invalidations().IsEmpty());
        bench.views[0].projection = render::ViewProjection::Orthographic;
        bench.views[0].orthoWidth = 2000.0;
        REQUIRE(bench.Frame());
        CHECK(matches() && bench.Virtual().Invalidations().IsEmpty() == (stops == 0));
    }
}

// 화면이 그리는 지형의 LOD가 많이 바뀌면 그 지형의 페이지를 버린다. 높이 차의 표가 없으면 그대로다.
TEST(RendererVirtualShadows_TerrainLodsFollowTheView) {
    for (uint32 measured = 0; measured < 2; ++measured) {
        SystemAllocator allocator;
        Bench bench(allocator);
        float deltas[15];
        for (float& delta : deltas) {
            delta = 1000.0f;
        }

        render::RenderTerrainAdd terrain{terrain_draw_bench::Terrain(0),
                                         terrain_draw_bench::TerrainAt(1000.0)};
        terrain.desc.materials = Span<const render::RenderMaterialId>(&Surface, 1);
        terrain.desc.lod0ScreenSizeSquared = 0.03f;
        terrain.desc.lod1ScreenSizeSquared = 0.02f;
        if (measured != 0) {
            terrain.desc.mipToMipMaxDeltas = deltas;
        }

        render::SceneChangeList changes;
        changes.terrainAdds = Span<const render::RenderTerrainAdd>(&terrain, 1);
        bench.views[0].forcedLod = 0;
        REQUIRE(bench.surface.ready && bench.Start(changes) && bench.Frame() && bench.Frame());
        REQUIRE(bench.Virtual().ViewCount() == 1u);
        CHECK(bench.Virtual().Invalidations().IsEmpty());
        bench.views[0].forcedLod = 1;
        REQUIRE(bench.Frame());

        // 해와 지역 광원 둘 다다.
        const render::VirtualShadowMapList& maps = *bench.Virtual().Maps();
        uint32 clipmaps = 0;
        uint32 locals = 0;
        for (const render::VirtualShadowInvalidation& box : bench.Virtual().Invalidations()) {
            CHECK(box.center == terrain.desc.bounds.origin && box.touchesStatic && !box.wholeMaps);
            (maps.Maps()[box.firstMap].clipmap ? clipmaps : locals) += 1;
        }

        CHECK((clipmaps != 0) == (measured != 0) && (locals != 0) == (measured != 0));
        REQUIRE(bench.Frame());
        CHECK(bench.Virtual().Invalidations().IsEmpty());
    }
}

// 가상 그림자의 화면 view가 종류(방향광인가)마다 그리는 묶음의 LOD(bit)다. LOD의 메시는 1과 2다.
uint32 DrawnLods(const Bench& bench, usize view, bool clipmap) noexcept {
    const render::VirtualShadowMeshDraws& draws = bench.Virtual().View(view).draws;
    uint32 lods = 0;
    for (const render::VirtualShadowMeshGroup& group : draws.View().groups) {
        const uint32 map = draws.Lights()[group.light].firstMap;
        if (bench.Virtual().Maps()->Maps()[map].clipmap != clipmap) {
            continue;
        }

        for (const uint32 draw : draws.DrawLists().Slice(group.firstDraw, group.drawCount)) {
            const uint32 mesh = draws.Draws()[draw].mesh.slot.index;
            lods |= mesh == 0 ? 0u : 1u << (mesh - 1);
        }
    }

    return lods;
}

// 해는 화면마다 그 화면이 고른 LOD로, 지역 광원은 화면들이 함께 고른 가장 자세한 LOD로 그린다.
// 모든 광원이 가상 그림자라 atlas가 비어도 함께 쓰는 LOD를 고른다. LOD가 바뀐 것으로는 페이지를
// 버리지 않는다.
TEST(RendererVirtualShadows_MeshesUseTheChosenLods) {
    constexpr uint32 First = 1u;
    constexpr uint32 Second = 2u;
    constexpr double Near = 700.0;
    constexpr double Far = -2500.0;
    struct Case {
        usize viewCount;
        double cameras[2];
        uint32 sun[2];
        uint32 local;
    };
    const Case cases[] = {{1, {Near, Near}, {First, First}, First},
                          {1, {Far, Near}, {Second, First}, Second},
                          {2, {Near, Far}, {First, Second}, First},
                          {2, {Far, Near}, {Second, First}, First},
                          {2, {Far, Far}, {Second, Second}, Second}};
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    const render::RenderMeshId meshes[] = {renderer_test::BoxMeshId(1),
                                           renderer_test::BoxMeshId(2)};
    const render::RenderMeshAdd meshAdds[] = {{meshes[0], bench.mesh}, {meshes[1], bench.mesh}};
    render::RenderInstanceGroupValues values = renderer_test::GroupValues(1);
    values.lodSelection = render::RenderInstanceLodSelection::Instance;
    render::RenderInstanceAdd add = renderer_test::GroupAddOf(
        InstanceCount, renderer_test::TranslationOf(1000.0), renderer_test::PlainInstanceFlags);
    add.desc.mesh = meshes[0];
    add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&Surface, 1);
    renderer_test::GroupUpdate update(allocator, add.id, values);
    update.Spawn(0, renderer_test::GroupLocalAt(0.0, 0.0, 0.0));
    const render::RenderInstanceLod lods[] = {
        {0, meshes[0], Span<const render::RenderMaterialId>(&Surface, 1), 1.0f},
        {1, meshes[1], Span<const render::RenderMaterialId>(&Surface, 1), 0.1f}};
    const render::RenderInstanceLods list{add.id, lods};
    render::SceneChangeList changes = renderer_test::GroupChanges(update.View(), &add);
    changes.meshAdds = meshAdds;
    changes.instanceLods = Span<const render::RenderInstanceLods>(&list, 1);
    REQUIRE(bench.Frame(changes) && bench.Frame() && bench.Frame());
    for (const Case& test : cases) {
        bench.viewCount = test.viewCount;
        for (uint32 view = 0; view < 2; ++view) {
            bench.views[view].cameraLocation = Vec3d(test.cameras[view], 0.0, 0.0);
        }

        REQUIRE(bench.Frame() && bench.Virtual().ViewCount() == test.viewCount);
        REQUIRE(bench.renderer.Shadows().views.IsEmpty());
        CHECK(bench.Virtual().Invalidations().IsEmpty());
        for (uint32 view = 0; view < test.viewCount; ++view) {
            CHECK(DrawnLods(bench, view, true) == test.sun[view]);
            CHECK(DrawnLods(bench, view, false) == test.local);
        }
    }
}

// 풀이 넘쳤다는 수를 받으면 다음 프레임부터 모든 광원이 같은 만큼 성긴 단계나 mip을 쓴다(13.2절).
TEST(RendererVirtualShadows_AFullPoolCoarsensEveryLight) {
    for (uint32 orthographic = 0; orthographic < 2; ++orthographic) {
        SystemAllocator allocator;
        Bench bench(allocator);
        // 지역 광원이 가장 또렷한 mip에서 잘리지 않게 카메라를 광원의 구 밖에 둔다.
        constexpr uint32 LocalRows[] = {SpotRow, PointRow};
        for (const uint32 row : LocalRows) {
            bench.lights[row].attenuationRadius = 700.0;
        }

        if (orthographic != 0) {
            bench.views[0].projection = render::ViewProjection::Orthographic;
            bench.views[0].orthoWidth = 2000.0;
        }

        REQUIRE(bench.surface.ready && bench.Start() && bench.Frame());
        const RendererVirtualShadows& shadows = bench.Virtual();
        REQUIRE(shadows.Maps() != nullptr);
        CHECK(shadows.PoolBias() == 0.0);
        double before[LightCount] = {};
        uint32 mips[LightCount] = {};
        const auto mapOf = [&shadows](uint32 row) noexcept -> const render::VirtualShadowMap& {
            return shadows.Maps()->Maps()[shadows.Maps()->FirstMap(shadows.LightOf(row, 0))];
        };
        for (uint32 row = 0; row < LightCount; ++row) {
            REQUIRE(bench.ReadsVirtual(0, row));
            before[row] = mapOf(row).detailBias;
            mips[row] = mapOf(row).firstMip;
        }

        render::VirtualShadowPageStats stats;
        stats.frame = 1;
        stats.poolPages = shadows.Settings().maxPages;
        stats.usedPages = stats.poolPages;
        stats.failedRequests = stats.poolPages * 100;
        // 다른 장면과 다른 크기의 풀에서 잰 수는 보지 않는다.
        bench.renderer.VirtualShadows().ReportPages(render::RenderSceneId{32, 1, 0}, stats);
        ++stats.poolPages;
        bench.renderer.VirtualShadows().ReportPages(Scene, stats);
        REQUIRE(bench.Frame());
        CHECK(shadows.PoolBias() == 0.0);

        --stats.poolPages;
        bench.renderer.VirtualShadows().ReportPages(Scene, stats);
        REQUIRE(bench.Frame());
        CHECK(shadows.PoolBias() == render::VirtualShadowMaxPoolBias);
        for (uint32 row = 0; row < LightCount; ++row) {
            CHECK(math::Abs(mapOf(row).detailBias - before[row] -
                            render::VirtualShadowMaxPoolBias) < 1e-9);
        }

        // 지역 광원은 표도 그만큼 작아진다.
        CHECK(mapOf(SpotRow).firstMip > mips[SpotRow]);
        CHECK(mapOf(PointRow).firstMip > mips[PointRow]);

        REQUIRE(bench.renderer.RemoveScene(Scene));
        CHECK(shadows.PoolBias() == 0.0);
    }
}

// 어느 할당이 실패해도 결과는 비거나 온전하고, 다음 프레임은 다시 된다.
TEST(RendererVirtualShadows_AllocationFailure) {
    for (uint64 attempt = 1;; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator failing(system);
        Bench bench(failing);
        bench.viewCount = 2;
        // 첫 프레임은 끄고 지나가, 가상 그림자가 처음 만드는 것만 실패하게 한다.
        bench.settings.virtualShadows.enabled = false;
        bench.renderer.SetSystemSettings(bench.settings);
        REQUIRE(bench.surface.ready && bench.Start() && bench.Frame());
        bench.settings.virtualShadows.enabled = true;
        bench.renderer.SetSystemSettings(bench.settings);
        failing.FailOnAttempt(attempt);
        const bool applied = bench.Frame();
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        const RendererVirtualShadows& shadows = bench.Virtual();
        CHECK((shadows.Maps() == nullptr) == (shadows.ViewCount() == 0u));
        CHECK(!applied || shadows.ViewCount() == 2u);
        REQUIRE(bench.Frame());
        CHECK(shadows.ViewCount() == 2u && bench.ReadsVirtual(1, SunRow));
        if (!reached) {
            CHECK(applied && attempt > 4);
            break;
        }
    }
}

} // namespace renderer_virtual_shadows_tests_file
