#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/SkyLightTimeSlice.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/RaySceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 하늘 메시 시험이다(Docs/Design/Renderer 53.2절 FU2): 하늘 section의 항목, 주 pass·capture 표시
// 플래그, 대기 pass의 하늘 화소 건너뛰기, capture view의 대기, 실시간 sky light capture 주기.
using namespace rocks;

namespace sky_mesh_tests_file {

using render::MeshPass;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMaterialId;
using render::RenderMeshId;
using render::RenderSceneId;

constexpr RenderSceneId Scene{17, 1, 0};
constexpr RenderMeshId Mesh{SlotHandle{0, 1}};
constexpr uint32 SkyResolution = 32;

RenderInstanceId Instance(uint32 index) noexcept {
    return RenderInstanceId{SlotHandle{index, 1}};
}

RenderMaterialId Material(uint32 index) noexcept {
    return RenderMaterialId{SlotHandle{index, 1}};
}

// 행의 pass 항목 수다.
uint32 ItemCount(const render::RenderScene& scene, uint32 row, MeshPass pass) noexcept {
    uint32 count = 0;
    for (const render::DrawItemKey& item : scene.DrawItems(row)) {
        count += item.pass == pass ? 1u : 0u;
    }

    return count;
}

uint32 InstanceTotal(const Array<render::InstanceBatch>& batches) noexcept {
    uint32 count = 0;
    for (const render::InstanceBatch& batch : batches) {
        count += batch.count;
    }

    return count;
}

// 렌더러와 머티리얼 둘(0 보통 불투명, 1 하늘)·메시·view 하나다. 인스턴스 0은 불투명 판, 1은 하늘
// 메시다(둘 다 카메라를 감싼다 — 어느 방향 view에도 보인다).
struct SkyBench {
    SkyBench() noexcept
        : scheduler(allocator), renderer(allocator, {&scheduler, render::DefaultFrameSlots}),
          surface(allocator, {}), sky(allocator, SkyOptions()) {
        renderer.SetMaterialContext(&context.context);
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.bounds.extent = Vec3d(500.0, 500.0, 500.0);
        mesh.bounds.sphereRadius = 866.1;
        view.id = render::ViewId{SlotHandle{0, 1}};
        view.renderSize = IntVec2(64, 64);
        view.bufferSize = IntVec2(64, 64);
        ready = surface.ready && sky.ready;
    }

    static renderer_test::TestMaterialOptions SkyOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.isSky = true;
        return options;
    }

    static render::RenderInstanceDesc InstanceWith(const RenderMaterialId& material,
                                                   uint32 extraFlags) noexcept {
        render::RenderInstanceDesc desc;
        desc.mesh = Mesh;
        desc.localToWorld = Mat4d::Identity();
        desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        desc.flags |= extraFlags;
        return desc;
    }

    // 첫 프레임이다: 머티리얼·메시·인스턴스를 넣고 changes의 나머지(광원 등)를 함께 적용한다.
    bool Start(render::SceneChangeList changes, uint32 surfaceFlags, uint32 skyFlags) noexcept {
        const render::RenderMaterialAdd materialAdds[] = {{surfaceId, surface.Desc()},
                                                          {skyId, sky.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh}};
        const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(surfaceId, surfaceFlags)},
                                          {Instance(1), InstanceWith(skyId, skyFlags)}};
        changes.materialAdds = materialAdds;
        changes.meshAdds = meshAdds;
        changes.adds = adds;
        return Frame(changes);
    }

    bool Frame(const render::SceneChangeList& changes) noexcept {
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    render::Renderer renderer;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial surface;
    renderer_test::TestMaterial sky;
    const RenderMaterialId surfaceId = Material(0);
    const RenderMaterialId skyId = Material(1);
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::ViewDesc view;
    bool ready = false;
};

render::SceneChangeList WithAtmosphere(bool renderInMainPass) noexcept {
    render::SceneChangeList changes;
    changes.skyAtmosphereChanged = true;
    changes.skyAtmosphere.present = true;
    changes.skyAtmosphere.renderInMainPass = renderInMainPass;
    return changes;
}

render::RenderSkyLightDesc RealTimeSky() noexcept {
    render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.source = render::RenderSkyLightSource::CapturedScene;
    sky.realTimeCapture = true;
    sky.cubemapResolution = SkyResolution;
    return sky;
}

// 시험 1: 하늘 section은 Sky·Wireframe·hit proxy 항목만 갖는다. view의 하늘 묶음은 base 묶음과
// 떨어져 있고 대기 상수에 하늘 화소를 건너뛰는 표지가 켜진다.
TEST(SkyMesh_ItemsAndViewBatches) {
    SkyBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Start(WithAtmosphere(true), 0, 0));
    const render::RenderScene* scene = bench.renderer.FindScene(Scene);
    REQUIRE(scene != nullptr);
    CHECK(scene->HasSkySections());
    CHECK(scene->DrawItems(1).Size() == 3);
    CHECK(ItemCount(*scene, 1, MeshPass::Sky) == 1);
    CHECK(ItemCount(*scene, 1, MeshPass::Wireframe) == 1);
    CHECK(ItemCount(*scene, 1, MeshPass::HitProxy) == 1);
    CHECK(ItemCount(*scene, 0, MeshPass::Sky) == 0 &&
          ItemCount(*scene, 0, MeshPass::BasePass) == 1);

    REQUIRE(bench.renderer.Views().Size() == 1);
    const render::RenderViewResult& view = bench.renderer.Views()[0];
    CHECK(InstanceTotal(view.baseBatches) == 1 && InstanceTotal(view.skyBatches) == 1);
    CHECK(view.skyBatches[0].material == bench.skyId);
    CHECK(view.hasSkyMaterial && view.skyAtmosphereMainPass);
    CHECK((view.skyAtmosphereConstants.atmosphereFlags.x &
           render::SkyAtmosphereFlagSkipSkyPixels) != 0);

    // 하늘 메시를 지우면 대기가 다시 하늘을 그린다.
    const RenderInstanceId removes[] = {Instance(1)};
    render::SceneChangeList removal;
    removal.removes = removes;
    REQUIRE(bench.Frame(removal));
    const render::RenderViewResult& bare = bench.renderer.Views()[0];
    CHECK(!scene->HasSkySections() && !bare.hasSkyMaterial && bare.skyBatches.IsEmpty());
    CHECK((bare.skyAtmosphereConstants.atmosphereFlags.x &
           render::SkyAtmosphereFlagSkipSkyPixels) == 0);
}

// 시험 2: 주 pass에 그리지 않는 인스턴스는 깊이·base·하늘 묶음에서 빠지고 custom depth에는 남는다.
TEST(SkyMesh_NoMainPassKeepsCustomDepth) {
    SkyBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Start(WithAtmosphere(true), render::RenderInstanceNoMainPass,
                        render::RenderInstanceNoMainPass));
    const render::RenderViewResult& hidden = bench.renderer.Views()[0];
    CHECK(hidden.visibleRows.Size() == 2);
    CHECK(hidden.batches.IsEmpty() && hidden.baseBatches.IsEmpty() && hidden.skyBatches.IsEmpty());
    CHECK(!hidden.hasSkyMaterial);

    // 플래그만 바꿔도 다음 프레임에 돌아온다(항목은 다시 만들지 않는다).
    const render::RenderScene* scene = bench.renderer.FindScene(Scene);
    REQUIRE(scene != nullptr);
    const uint64 rebuilds = scene->DrawItemRebuilds();
    const render::RenderInstanceFlagsUpdate shown[] = {
        {Instance(0), scene->Flags(0) & ~static_cast<uint32>(render::RenderInstanceNoMainPass)},
        {Instance(1), scene->Flags(1) & ~static_cast<uint32>(render::RenderInstanceNoMainPass)}};
    render::SceneChangeList changes;
    changes.flagUpdates = shown;
    REQUIRE(bench.Frame(changes));
    const render::RenderViewResult& visible = bench.renderer.Views()[0];
    CHECK(InstanceTotal(visible.baseBatches) == 1 && InstanceTotal(visible.skyBatches) == 1);
    CHECK(scene->DrawItemRebuilds() == rebuilds);
}

// 시험 3: 실시간 sky light는 하늘 메시가 있으면 face view 여섯으로 그 메시만 찍는다. 노출은
// 2⁻⁴이고, 시간 분할이면 12프레임마다 다시 찍는다. 대기의 주 pass 표시는 capture view에 뜻이 없다.
TEST(SkyMesh_RealTimeSkyLightCapture) {
    SkyBench bench;
    REQUIRE(bench.ready);
    render::SceneChangeList first = WithAtmosphere(false);
    first.skyLightChanged = true;
    first.skyLight = RealTimeSky();
    REQUIRE(bench.Start(first, 0, 0));
    const render::SkyLightFrame& frame = bench.renderer.SkyLight();
    CHECK(frame.present && frame.sceneCapture && frame.skyMeshes && frame.captureViews);
    CHECK(!frame.atmosphere && !frame.cloud);
    REQUIRE(bench.renderer.Views().Size() == 1 + render::ReflectionCaptureFaceCount);
    CHECK(!bench.renderer.Views()[0].skyAtmosphereMainPass);
    uint32 skyFaces = 0;
    for (uint32 face = 0; face < render::ReflectionCaptureFaceCount; ++face) {
        const render::RenderViewResult& view = bench.renderer.Views()[1 + face];
        CHECK(view.skyLightCapture && view.reflectionCapture && view.captureFace == face);
        CHECK(view.view.preExposure == frame.exposure && frame.exposure == 1.0f / 16.0f);
        CHECK(view.constants.reflectionCaptureParameters.x == 1u);
        CHECK(view.batches.IsEmpty() && view.baseBatches.IsEmpty() &&
              view.translucentBatches.IsEmpty());
        CHECK(view.skyAtmosphereMainPass);
        skyFaces += InstanceTotal(view.skyBatches);
    }

    CHECK(skyFaces == render::ReflectionCaptureFaceCount);

    // 열한 프레임은 쉬고 열두 번째에 다시 찍는다.
    for (uint32 index = 1; index < render::SkyLightTimeSliceStateCount; ++index) {
        REQUIRE(bench.Frame(render::SceneChangeList{}));
        CHECK(bench.renderer.SkyLight().sceneCapture && !bench.renderer.SkyLight().captureViews);
    }

    REQUIRE(bench.Frame(render::SceneChangeList{}));
    CHECK(bench.renderer.SkyLight().captureViews);

    // 시간 분할을 끄면 매 프레임이다.
    render::RendererSystemSettings settings;
    settings.skyLightTimeSlice.enabled = false;
    bench.renderer.SetSystemSettings(settings);
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(bench.Frame(render::SceneChangeList{}));
        CHECK(bench.renderer.SkyLight().captureViews);
    }

    // 하늘 메시가 없으면 대기 capture 계산으로 돌아간다.
    const RenderInstanceId removes[] = {Instance(1)};
    render::SceneChangeList removal;
    removal.removes = removes;
    REQUIRE(bench.Frame(removal));
    CHECK(!bench.renderer.SkyLight().sceneCapture && bench.renderer.SkyLight().atmosphere);
}

// 시험 4: 실시간 capture 표시를 끈 하늘 메시는 face view에 없고, 대기가 그 하늘을 그린다. 장면
// capture(실시간 아님)는 반사 capture 표시를 본다.
TEST(SkyMesh_CaptureVisibilityFlags) {
    SkyBench bench;
    REQUIRE(bench.ready);
    render::SceneChangeList first = WithAtmosphere(true);
    first.skyLightChanged = true;
    first.skyLight = RealTimeSky();
    REQUIRE(bench.Start(first, render::RenderInstanceNoReflectionCapture,
                        render::RenderInstanceNoRealTimeSkyCapture));
    REQUIRE(bench.renderer.Views().Size() == 1 + render::ReflectionCaptureFaceCount);
    const render::RenderViewResult& main = bench.renderer.Views()[0];
    CHECK(InstanceTotal(main.baseBatches) == 1 && main.hasSkyMaterial);
    for (uint32 face = 0; face < render::ReflectionCaptureFaceCount; ++face) {
        const render::RenderViewResult& view = bench.renderer.Views()[1 + face];
        CHECK(view.skyBatches.IsEmpty() && !view.hasSkyMaterial);
        CHECK((view.skyAtmosphereConstants.atmosphereFlags.x &
               render::SkyAtmosphereFlagSkipSkyPixels) == 0);
    }

    render::SceneChangeList captured;
    captured.skyLightChanged = true;
    captured.skyLight = RealTimeSky();
    captured.skyLight.realTimeCapture = false;
    REQUIRE(bench.Frame(captured));
    CHECK(bench.renderer.SkyLight().captureViews && !bench.renderer.SkyLight().skyMeshes);
    REQUIRE(bench.renderer.Views().Size() == 1 + render::ReflectionCaptureFaceCount);
    for (uint32 face = 0; face < render::ReflectionCaptureFaceCount; ++face) {
        const render::RenderViewResult& view = bench.renderer.Views()[1 + face];
        CHECK(view.baseBatches.IsEmpty() && InstanceTotal(view.skyBatches) == 1);
        CHECK(view.view.preExposure == 1.0f);
    }
}

// 대기를 지나는 경로 추적 view는 하늘 pass, 하늘 메시, 공중 원근을 그리지 않고, 볼륨 안개는
// Raster의 안개를 대신한다(Docs/Design/RayScene 13.1절).
TEST(SkyMesh_TracedVolumesReplaceTheRasterPasses) {
    SkyBench bench;
    REQUIRE(bench.ready);
    render::RaySceneCaps caps;
    caps.supported = caps.hitMaterials = caps.pathTracing = true;
    bench.renderer.SetRaySceneCaps(caps);
    bench.view.renderMode = render::RenderMode::PathTracing;
    render::SceneChangeList changes = WithAtmosphere(true);
    changes.fogChanged = true;
    changes.fog.present = true;
    changes.fog.density[0] = 2.0e-5f;
    REQUIRE(bench.Start(changes, 0, 0));
    REQUIRE(bench.renderer.Views().Size() == 1);
    // 볼륨 안개를 끈 안개와 기본 설정의 대기는 Raster가 그린다.
    const auto dropsAerial = [](const render::RenderViewResult& view) noexcept {
        return (view.skyAtmosphereConstants.atmosphereFlags.x &
                render::SkyAtmosphereFlagAerialPerspectiveOnSurfaces) == 0;
    };
    const render::RenderViewResult& raster = bench.renderer.Views()[0];
    CHECK(raster.view.pathTraced && raster.fogPass && raster.heightFog);
    CHECK(raster.skyAtmosphereMainPass && raster.hasSkyMaterial && !dropsAerial(raster));
    CHECK(!raster.pathTracingVolumes.fog && !raster.pathTracingVolumes.atmosphere);

    render::SceneChangeList volumetric;
    volumetric.fogChanged = true;
    volumetric.fog = changes.fog;
    volumetric.fog.volumetricFog = true;
    bench.view.post.pathTracing.referenceAtmosphere = true;
    REQUIRE(bench.Frame(volumetric));
    REQUIRE(bench.renderer.Views().Size() == 1);
    const render::RenderViewResult& traced = bench.renderer.Views()[0];
    CHECK(traced.pathTracingVolumes.fog && traced.pathTracingVolumes.atmosphere);
    CHECK(!traced.fogPass && !traced.heightFog && !traced.volumetricFog.enabled);
    CHECK(!traced.skyAtmosphereMainPass && !traced.hasSkyMaterial && traced.skyBatches.IsEmpty());
    CHECK(dropsAerial(traced));

    // 같은 장면의 Raster view는 그대로다.
    bench.view.renderMode = render::RenderMode::Raster;
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    const render::RenderViewResult& drawn = bench.renderer.Views()[0];
    CHECK(drawn.fogPass && drawn.volumetricFog.enabled && drawn.skyAtmosphereMainPass);
    CHECK(drawn.hasSkyMaterial && !dropsAerial(drawn) && !drawn.pathTracingVolumes.fog);
}

// 대기를 지나는 경로 추적 view는 구름도 경로가 걷고, Raster의 구름과 그림자 맵은 만들지 않는다
// (RayScene 13.9절).
TEST(SkyMesh_TracedCloudsReplaceTheRasterClouds) {
    SkyBench bench;
    REQUIRE(bench.ready);
    render::RaySceneCaps caps;
    caps.supported = caps.hitMaterials = caps.pathTracing = true;
    bench.renderer.SetRaySceneCaps(caps);
    bench.view.renderMode = render::RenderMode::PathTracing;
    bench.view.post.pathTracing.referenceAtmosphere = true;
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.6, 0.0, 0.8);
    sun.tangent = Vec3d(0.0, 1.0, 0.0);
    sun.color = Vec3d(1.0, 1.0, 1.0);
    sun.atmosphereSunLightIndex = 0;
    sun.castCloudShadows = true;
    const render::RenderLightAdd lightAdds[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    render::SceneChangeList changes = WithAtmosphere(true);
    changes.lightAdds = lightAdds;
    changes.volumetricCloudChanged = true;
    changes.volumetricCloud.present = true;
    changes.volumetricCloud.material = bench.surfaceId;
    REQUIRE(bench.Start(changes, 0, 0));
    REQUIRE(bench.renderer.Views().Size() == 1);
    const render::RenderViewResult& traced = bench.renderer.Views()[0];
    CHECK(traced.view.pathTraced && traced.pathTracingVolumes.clouds);
    CHECK(!traced.volumetricCloud && !traced.volumetricCloudShadow);
    // 구름의 상수는 경로의 구름 pass가 읽는다.
    CHECK(traced.volumetricCloudMaterial == bench.surfaceId);
    CHECK(traced.pathTracingVolumes.rows[render::PathVolumeCloudRow + 4].x == 0.0f);

    render::RendererSystemSettings settings;
    settings.pathTracing.referenceClouds = false;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    const render::RenderViewResult& layered = bench.renderer.Views()[0];
    CHECK(layered.pathTracingVolumes.atmosphere && !layered.pathTracingVolumes.clouds);
    CHECK(layered.volumetricCloud && layered.volumetricCloudShadow);

    bench.renderer.SetSystemSettings(render::RendererSystemSettings{});
    bench.view.renderMode = render::RenderMode::Raster;
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    const render::RenderViewResult& drawn = bench.renderer.Views()[0];
    CHECK(drawn.volumetricCloud && drawn.volumetricCloudShadow);
    CHECK(!drawn.pathTracingVolumes.clouds);
}

// 경로 추적 view는 이질 볼륨을 격자에 담고 Raster의 볼륨 목록은 비운다(RayScene 13.8절).
TEST(SkyMesh_TracedVoxelGridReplacesTheRasterVolumes) {
    SkyBench bench;
    REQUIRE(bench.ready);
    render::RaySceneCaps caps;
    caps.supported = caps.hitMaterials = caps.pathTracing = true;
    bench.renderer.SetRaySceneCaps(caps);
    bench.view.renderMode = render::RenderMode::PathTracing;
    bench.view.renderPath = render::RenderPath::Deferred;
    render::RenderHeterogeneousVolumeAdd volume;
    volume.id = render::RenderHeterogeneousVolumeId{SlotHandle{0, 1}};
    volume.desc.localToWorld = Mat4d::Translation(Vec3d(400.0, 0.0, 0.0));
    volume.desc.localBoundsExtent = Vec3(50.0f, 50.0f, 50.0f);
    volume.desc.material = bench.surfaceId;
    render::SceneChangeList changes;
    changes.heterogeneousVolumeAdds = Span<const render::RenderHeterogeneousVolumeAdd>(&volume, 1);
    REQUIRE(bench.Start(changes, 0, 0));
    REQUIRE(bench.renderer.Views().Size() == 1);
    const render::RenderViewResult& traced = bench.renderer.Views()[0];
    CHECK(traced.view.pathTraced && traced.pathTracingVolumes.heterogeneous);
    CHECK(!traced.pathTracingGrid.IsEmpty() && traced.pathTracingGrid.volumes.Size() == 1);
    CHECK(traced.heterogeneousVolumes.volumes.IsEmpty());

    // view가 이질 볼륨을 끄면 격자도 없다.
    bench.view.heterogeneousVolumes = false;
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    const render::RenderViewResult& hidden = bench.renderer.Views()[0];
    CHECK(hidden.pathTracingGrid.IsEmpty() && !hidden.pathTracingVolumes.heterogeneous);

    bench.view.heterogeneousVolumes = true;
    bench.view.renderMode = render::RenderMode::Raster;
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    const render::RenderViewResult& drawn = bench.renderer.Views()[0];
    CHECK(drawn.pathTracingGrid.IsEmpty() && drawn.heterogeneousVolumes.volumes.Size() == 1);
}

} // namespace sky_mesh_tests_file
