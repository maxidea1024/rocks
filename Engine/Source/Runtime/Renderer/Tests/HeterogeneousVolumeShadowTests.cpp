#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderHeterogeneousVolumeTable.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/ShadowSetup.h>
#include <TestSupport/Test.h>

// HV6a·HV6b 시험이다(Docs/Design/Renderer 47.5e절): 설정 CVar·판정 함수, 광원·시전 볼륨 고르기, 맵
// 설정 행렬(directional 방식 0, spot, point 6면, autofit 빈 단), 기록 배치(머리 둘)·광원 칸 10.y·
// 상한·AVSM 면 칸, Beer 보간·합치기·표본(면 고르기·단 섞기·경계 밖). AVSM 참조는
// HeterogeneousVolumeAvsmTests.cpp다.
namespace rocks::test {

namespace heterogeneous_volume_shadow_tests_file {

using platform::PlatformMath;
using render::HeterogeneousVolumeBeerTexel;
using render::HeterogeneousVolumeBounds;
using render::HeterogeneousVolumeCascadeMode;
using render::HeterogeneousVolumeSettings;
using render::HeterogeneousVolumeShadowMapSetup;
using render::RenderHeterogeneousVolumeAdd;
using render::RenderHeterogeneousVolumeDesc;
using render::RenderHeterogeneousVolumeId;
using render::RenderHeterogeneousVolumeTable;
using render::SceneChangeList;
using render::ShadowViewSetup;

constexpr double ShadowTolerance = 1.0e-6;

bool HvShadowNear(double actual, double expected, double tolerance = ShadowTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// 시험 view(원점, +X를 본다, 90°)다.
render::RenderView MakeShadowView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1280, 720);
    desc.bufferSize = IntVec2(1280, 720);
    return render::MakeRenderView(desc).Value();
}

// 점 translated를 면 행렬로 보낸 동차 나눗셈 결과다.
Vec3d Project(const render::HeterogeneousVolumeShadowFace& face, const Vec3d& translated) noexcept {
    const Vec4d q = face.translatedWorldToShadow.TransformVector4(Vec4d::Point(translated));
    return Vec3d(q.x / q.w, q.y / q.w, q.z / q.w);
}

// 모든 점을 (0.5, 0.5, 0.5)로 보내는 면 행렬이다(표본 시험 — 면마다 자기 영역 중앙을 읽는다).
Mat4d CenterMatrix() noexcept {
    return Mat4d::FromRows(Vec4d(0.0, 0.0, 0.0, 0.0), Vec4d(0.0, 0.0, 0.0, 0.0),
                           Vec4d(0.0, 0.0, 0.0, 0.0), Vec4d(0.5, 0.5, 0.5, 1.0));
}

// 면마다 같은 텍셀(T₀ = 0, T₁ = 1000, τ₀ = τ₁ = value)을 채운 폭 resolution × faces 층이다.
void FillFaces(Array<HeterogeneousVolumeBeerTexel>& texels, int32 resolution, uint32 faces,
               const float* values) noexcept {
    const int32 width = resolution * static_cast<int32>(faces);
    REQUIRE(texels.TryResize(static_cast<usize>(width * resolution)));
    for (int32 y = 0; y < resolution; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const float value = values[x / resolution];
            texels[static_cast<usize>(y * width + x)] =
                HeterogeneousVolumeBeerTexel{0.0f, 1000.0f, value, value};
        }
    }
}

render::RenderLightDesc DirectionalDown() noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    // 빛이 아래(−Z)로 나아간다(desc.direction은 그 반대).
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.castShadows = true;
    light.castVolumetricShadow = true;
    return light;
}

} // namespace heterogeneous_volume_shadow_tests_file

using namespace heterogeneous_volume_shadow_tests_file;

// CVar 기본값(UE 같은 값)·대입과 판정 함수(종류 = HV 종류 ∧ 그림자 종류, cascade 방식, snapping,
// 해상도 clamp)다.
TEST(Renderer_HeterogeneousVolumeShadowSettings) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(!volume.shadows && volume.shadowType == 1 && volume.shadowResolution == 512 &&
              volume.shadowPrecision == 0 && volume.shadowNearClippingDistance == 1.0f);
        CHECK(volume.shadowCascades == 1 && volume.shadowCascadePixelSnapping == 16);
        CHECK(volume.shadowLightTypeDirectional && volume.shadowLightTypePoint &&
              volume.shadowLightTypeSpot && volume.shadowLightTypeRect);
        // AVSM(47.5e절 HV6b)이다.
        CHECK(volume.shadowMaxSampleCount == 8 && volume.shadowAbsoluteErrorThreshold == 0.0f &&
              volume.shadowRelativeErrorThreshold == 0.05f && volume.shadowUseAvsmCompression &&
              !volume.lightingCacheUseAvsm);
    }

    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.heterogeneous_volumes.shadows", "1"},
        {"render.heterogeneous_volumes.shadows.type", "0"},
        {"render.heterogeneous_volumes.shadows.resolution", "256"},
        {"render.heterogeneous_volumes.shadows.precision", "1"},
        {"render.heterogeneous_volumes.shadows.near_clipping_distance", "5"},
        {"render.heterogeneous_volumes.shadows.cascades", "3"},
        {"render.heterogeneous_volumes.shadows.cascades.pixel_snapping", "0"},
        {"render.heterogeneous_volumes.shadows.light_type.point", "0"},
        {"render.heterogeneous_volumes.shadows.max_sample_count", "100"},
        {"render.heterogeneous_volumes.shadows.absolute_error_threshold", "0.25"},
        {"render.heterogeneous_volumes.shadows.relative_error_threshold", "0.5"},
        {"render.heterogeneous_volumes.shadows.use_avsm_compression", "0"},
        {"render.heterogeneous_volumes.lighting_cache.use_avsm", "1"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
    CHECK(volume.shadows && volume.shadowType == 0 && volume.shadowResolution == 256 &&
          volume.shadowPrecision == 1 && volume.shadowNearClippingDistance == 5.0f);
    CHECK(volume.shadowCascades == 3 && volume.shadowCascadePixelSnapping == 0 &&
          !volume.shadowLightTypePoint && volume.shadowLightTypeSpot);
    CHECK(volume.shadowMaxSampleCount == 100 && volume.shadowAbsoluteErrorThreshold == 0.25f &&
          volume.shadowRelativeErrorThreshold == 0.5f && !volume.shadowUseAvsmCompression &&
          volume.lightingCacheUseAvsm);
    // 표본 수 상한 clamp [2, 64]다.
    CHECK(render::HeterogeneousVolumeAvsmSampleCount(volume) == 64);

    // 판정 함수다.
    HeterogeneousVolumeSettings settings;
    CHECK(render::HeterogeneousVolumeShadowsForLightType(settings, render::RenderLightKind::Point));
    settings.lightTypePoint = false;
    CHECK(
        !render::HeterogeneousVolumeShadowsForLightType(settings, render::RenderLightKind::Point));
    settings.lightTypePoint = true;
    settings.shadowLightTypeRect = false;
    CHECK(!render::HeterogeneousVolumeShadowsForLightType(settings, render::RenderLightKind::Rect));
    CHECK(render::HeterogeneousVolumeShadowCascadeMode(settings) ==
          HeterogeneousVolumeCascadeMode::Frustums);
    CHECK(render::HeterogeneousVolumeShadowPixelSnapping(settings) == 16);
    settings.shadowCascades = 7;
    CHECK(render::HeterogeneousVolumeShadowCascadeMode(settings) ==
          HeterogeneousVolumeCascadeMode::Autofit);
    settings.shadowLightTypeDirectional = false;
    CHECK(render::HeterogeneousVolumeShadowCascadeMode(settings) ==
          HeterogeneousVolumeCascadeMode::Disabled);
    CHECK(render::HeterogeneousVolumeShadowPixelSnapping(settings) == 0);
    settings.shadowResolution = 0;
    CHECK(render::HeterogeneousVolumeShadowResolution(settings) == 1);
    settings.shadowResolution = 4096;
    CHECK(render::HeterogeneousVolumeShadowResolution(settings) == 2048);
    settings.shadowMaxSampleCount = 1;
    CHECK(render::HeterogeneousVolumeAvsmSampleCount(settings) == 2);
}

// 광원 고르기(종류·castVolumetricShadow·동적 그림자·wanted·shadows·shadowType)와 시전 볼륨(보임·
// 머티리얼·castShadow·그림자 view와 겹침, 행 순서)이다.
TEST(Renderer_HeterogeneousVolumeShadowLights) {
    SystemAllocator allocator;
    const render::RenderView view = MakeShadowView();
    render::RenderLightTable lights(allocator);
    const render::RenderLightAdd lightAdds[] = {
        {render::RenderLightId{SlotHandle{0, 1}}, DirectionalDown()}};
    SceneChangeList lightChanges;
    lightChanges.lightAdds = lightAdds;
    REQUIRE(lights.Reserve(lightChanges));
    lights.Apply(lightChanges);
    render::ViewLights visible(allocator);
    REQUIRE(lights.GatherViewLights(view, visible));
    REQUIRE(visible.directional.Size() == 1);

    render::ViewLightGrid grid(allocator);
    grid.directionalCount = 1;
    REQUIRE(grid.forwardLightData.TryResize(render::ForwardLightFloat4Count));
    grid.forwardLightData[6].y = 1.0f;

    // 행 0: 시전, 1: castShadow 꺼짐, 2: 숨김, 3: 시전(먼 곳 — 그림자 view 밖).
    const render::RenderMaterialId material{SlotHandle{1, 1}};
    RenderHeterogeneousVolumeDesc descs[4];
    const Vec3d positions[4] = {Vec3d(1000.0, 0.0, 0.0), Vec3d(1200.0, 0.0, 0.0),
                                Vec3d(1400.0, 0.0, 0.0), Vec3d(90000.0, 0.0, 0.0)};
    RenderHeterogeneousVolumeAdd volumeAdds[4];
    for (uint32 index = 0; index < 4; ++index) {
        descs[index].localToWorld = Mat4d::Translation(positions[index]);
        descs[index].localBoundsExtent = Vec3(50.0f, 50.0f, 50.0f);
        descs[index].material = material;
        descs[index].castShadow = true;
    }

    descs[1].castShadow = false;
    descs[2].visible = false;
    for (uint32 index = 0; index < 4; ++index) {
        volumeAdds[index] = {RenderHeterogeneousVolumeId{SlotHandle{index, 1}}, descs[index]};
    }

    RenderHeterogeneousVolumeTable table(allocator);
    SceneChangeList volumeChanges;
    volumeChanges.heterogeneousVolumeAdds = volumeAdds;
    REQUIRE(table.Reserve(volumeChanges));
    table.Apply(volumeChanges);

    // 이 view의 cascade 하나(1000 근처를 덮는 직교 view)와 다른 view의 cascade다.
    ShadowViewSetup cascade;
    cascade.kind = render::ShadowViewKind::Cascade;
    cascade.lightRow = visible.directional[0];
    cascade.origin = Vec3d(1000.0, 0.0, 0.0);
    cascade.halfWidth = 2000.0;
    cascade.depthRange = 2000.0;
    cascade.cascade.splitNear = 10.0;
    cascade.cascade.splitFar = 5000.0;
    ShadowViewSetup other = cascade;
    other.viewIndex = 1;
    other.origin = Vec3d(90000.0, 0.0, 0.0);
    const ShadowViewSetup shadowViews[] = {cascade, other};

    HeterogeneousVolumeSettings settings;
    settings.shadows = true;
    settings.shadowCascades = 0;
    render::HeterogeneousVolumeShadowView built(allocator);
    REQUIRE(render::BuildHeterogeneousVolumeShadowView(table, lights, visible, grid, shadowViews, 0,
                                                       settings, view, true, built));
    REQUIRE(built.maps.Size() == 1);
    CHECK(built.maps[0].lightIndex == 0 && built.maps[0].casterCount == 1 &&
          built.casters[built.maps[0].casterOffset].row == 0);
    CHECK(built.maps[0].setup.faceCount == 1 && built.maps[0].setup.directional &&
          !built.maps[0].setup.cascaded && built.resolution == 512);

    // 맵을 만들지 않는 조건들이다.
    const auto expectNone = [&](const HeterogeneousVolumeSettings& changed, bool wanted) {
        REQUIRE(render::BuildHeterogeneousVolumeShadowView(
            table, lights, visible, grid, shadowViews, 0, changed, view, wanted, built));
        CHECK(built.maps.IsEmpty() && built.casters.IsEmpty());
    };
    expectNone(settings, false);
    HeterogeneousVolumeSettings changed = settings;
    changed.shadows = false;
    expectNone(changed, true);
    // 종류 0은 AVSM 맵이다(47.5e절 HV6b — 고르기·설정은 Beer와 같다).
    changed = settings;
    changed.shadowType = 0;
    REQUIRE(render::BuildHeterogeneousVolumeShadowView(table, lights, visible, grid, shadowViews, 0,
                                                       changed, view, true, built));
    CHECK(built.maps.Size() == 1 && built.avsm && built.maxSampleCount == 8);
    changed = settings;
    changed.shadowLightTypeDirectional = false;
    expectNone(changed, true);
    grid.forwardLightData[6].y = 0.0f;
    expectNone(settings, true);
    grid.forwardLightData[6].y = 1.0f;
    // 다른 view의 cascade만 있으면 시전 볼륨이 겹치지 않는다(view 1의 cascade는 행 3과 겹친다).
    REQUIRE(render::BuildHeterogeneousVolumeShadowView(table, lights, visible, grid, shadowViews, 1,
                                                       settings, view, true, built));
    REQUIRE(built.maps.Size() == 1);
    CHECK(built.maps[0].casterCount == 1 && built.casters[built.maps[0].casterOffset].row == 3);
    // 구운 물체 타일은 앞 타일과 같은 투영이라 세지 않는다(30.6.6절 RS7e2c).
    ShadowViewSetup baked = cascade;
    baked.casters = render::ShadowCasterSet::Baked;
    REQUIRE(render::BuildHeterogeneousVolumeShadowView(table, lights, visible, grid,
                                                       Span<const ShadowViewSetup>(&baked, 1), 0,
                                                       settings, view, true, built));
    CHECK(built.maps.IsEmpty());
}

// directional 방식 0(globalBounds 중심 → uv (0.5, 0.5)·깊이 0.5, 광원 쪽 끝 → 깊이 1, 원점·평면),
// autofit 빈 단 = global, spot(축 위 점 → uv 중앙, 광원 쪽 깊이 1), point 6면(각 면 방향 점이 그 면
// 중앙), LOD 계수(cascade 1, CLOD 끔 1)다.
TEST(Renderer_HeterogeneousVolumeShadowSetup) {
    const render::RenderView view = MakeShadowView();
    const Vec3d camera = view.cameraLocation;
    const render::RenderLightDesc sun = DirectionalDown();
    HeterogeneousVolumeSettings settings;
    settings.shadowCascades = 0;
    render::HeterogeneousVolumeShadowSetupInput input;
    input.view = &view;
    input.light = &sun;
    input.globalBounds =
        HeterogeneousVolumeBounds{Vec3d(1000.0, 200.0, 300.0), Vec3d(50.0, 50.0, 50.0), 80.0};
    auto disabled = render::SetupHeterogeneousVolumeShadowMap(settings, input);
    REQUIRE(disabled);
    const HeterogeneousVolumeShadowMapSetup& sunSetup = disabled.Value();
    REQUIRE(sunSetup.faceCount == 1);
    CHECK(sunSetup.directional && !sunSetup.cascaded && sunSetup.resolution == 512);
    CHECK(HvShadowNear(sunSetup.maxTraceDistance, settings.maxShadowTraceDistance));
    const Vec3d center = input.globalBounds.origin - camera;
    const Vec3d atCenter = Project(sunSetup.faces[0], center);
    CHECK(HvShadowNear(atCenter.x, 0.5) && HvShadowNear(atCenter.y, 0.5) &&
          HvShadowNear(atCenter.z, 0.5));
    // 광원 쪽(빛이 오는 +Z) 구 끝이 깊이 1, 반대쪽 끝이 0이다.
    CHECK(HvShadowNear(Project(sunSetup.faces[0], center + Vec3d(0.0, 0.0, 80.0)).z, 1.0));
    CHECK(HvShadowNear(Project(sunSetup.faces[0], center - Vec3d(0.0, 0.0, 80.0)).z, 0.0));
    CHECK(HvShadowNear(sunSetup.faces[0].translatedOrigin.z, center.z + 80.0));
    // 평면 거리는 원점에서 빛 방향으로 잰다(중심은 반경 거리).
    const Vector4<double>& plane = sunSetup.faces[0].plane;
    CHECK(
        HvShadowNear(plane.x * center.x + plane.y * center.y + plane.z * center.z + plane.w, 80.0));
    // 역행렬이 shadow → translated다.
    const Vec4d back =
        sunSetup.faces[0].shadowToTranslatedWorld.TransformVector4(Vec4d(0.5, 0.5, 0.5, 1.0));
    CHECK(HvShadowNear(back.x / back.w, center.x, 1.0e-6) &&
          HvShadowNear(back.z / back.w, center.z, 1.0e-6));

    // autofit: 겹치는 볼륨이 없던 단(호출자가 global로 채운다)은 방식 0과 같은 행렬이다.
    settings.shadowCascades = 3;
    ShadowViewSetup cascades[2];
    cascades[0].kind = render::ShadowViewKind::Cascade;
    cascades[0].cascade.splitNear = 10.0;
    cascades[0].cascade.splitFar = 1000.0;
    cascades[0].cascade.fadeLength = 100.0;
    cascades[1] = cascades[0];
    cascades[1].cascade.splitNear = 1000.0;
    cascades[1].cascade.splitFar = 5000.0;
    cascades[1].cascade.fadeLength = 400.0;
    // 면은 먼 단부터다(UE ShadowsToProject — 47.5e절 개정 516).
    const ShadowViewSetup* const lightViews[] = {&cascades[1], &cascades[0]};
    const HeterogeneousVolumeBounds cascadeBounds[] = {
        input.globalBounds,
        HeterogeneousVolumeBounds{Vec3d(900.0, 0.0, 0.0), Vec3d(10.0, 10.0, 10.0), 17.0}};
    input.lightViews = Span<const ShadowViewSetup* const>(lightViews, 2);
    input.cascadeBounds = Span<const HeterogeneousVolumeBounds>(cascadeBounds, 2);
    auto autofit = render::SetupHeterogeneousVolumeShadowMap(settings, input);
    REQUIRE(autofit);
    REQUIRE(autofit.Value().faceCount == 2 && autofit.Value().cascaded);
    const Vec3d face0 = Project(autofit.Value().faces[0], center);
    CHECK(HvShadowNear(face0.x, 0.5) && HvShadowNear(face0.y, 0.5) && HvShadowNear(face0.z, 0.5));
    const Vec3d face1 = Project(autofit.Value().faces[1], Vec3d(900.0, 0.0, 0.0) - camera);
    CHECK(HvShadowNear(face1.x, 0.5) && HvShadowNear(face1.y, 0.5));
    // 분할은 (near, far, 더 가까운 단 fade, 이 단 fade)다. autofit 추적 거리는 설정 값 그대로다.
    CHECK(HvShadowNear(autofit.Value().faces[1].splitDepths.z, 0.0) &&
          HvShadowNear(autofit.Value().faces[1].splitDepths.w, 100.0) &&
          HvShadowNear(autofit.Value().faces[0].splitDepths.x, 1000.0) &&
          HvShadowNear(autofit.Value().faces[0].splitDepths.z, 100.0) &&
          HvShadowNear(autofit.Value().faces[0].splitDepths.w, 400.0));
    CHECK(HvShadowNear(autofit.Value().maxTraceDistance, settings.maxShadowTraceDistance));
    RenderHeterogeneousVolumeDesc volume;
    volume.voxelResolution = IntVec3(64, 64, 64);
    CHECK(render::HeterogeneousVolumeShadowLodFactor(settings, autofit.Value(), sun, nullptr,
                                                     volume, input.globalBounds,
                                                     input.globalBounds) == 1.0f);
    // cascade 단이 없으면 실패다.
    input.lightViews = {};
    CHECK(!render::SetupHeterogeneousVolumeShadowMap(settings, input));

    // spot: 광원 축(빛이 나아가는 +X) 위 점이 uv 중앙, near가 깊이 1·far가 0이다.
    render::RenderLightDesc spot;
    spot.kind = render::RenderLightKind::Spot;
    spot.position = Vec3d(0.0, 0.0, 500.0);
    spot.direction = Vec3d(-1.0, 0.0, 0.0);
    spot.attenuationRadius = 2000.0;
    ShadowViewSetup spotView;
    spotView.kind = render::ShadowViewKind::Spot;
    spotView.origin = spot.position;
    spotView.axisX = Vec3d(0.0, 1.0, 0.0);
    spotView.axisY = Vec3d(0.0, 0.0, -1.0);
    spotView.axisZ = Vec3d(1.0, 0.0, 0.0);
    spotView.cotHalfFov = 1.0;
    spotView.nearZ = 10.0;
    spotView.farZ = 2000.0;
    const ShadowViewSetup* const spotViews[] = {&spotView};
    input.light = &spot;
    input.lightViews = Span<const ShadowViewSetup* const>(spotViews, 1);
    auto spotSetup = render::SetupHeterogeneousVolumeShadowMap(settings, input);
    REQUIRE(spotSetup);
    REQUIRE(spotSetup.Value().faceCount == 1 && !spotSetup.Value().directional);
    const Vec3d lightTranslated = spot.position - camera;
    const Vec3d onAxis =
        Project(spotSetup.Value().faces[0], lightTranslated + Vec3d(700.0, 0.0, 0.0));
    CHECK(HvShadowNear(onAxis.x, 0.5) && HvShadowNear(onAxis.y, 0.5) && onAxis.z > 0.0 &&
          onAxis.z < 1.0);
    CHECK(
        HvShadowNear(Project(spotSetup.Value().faces[0], lightTranslated + Vec3d(10.0, 0.0, 0.0)).z,
                     1.0, 1.0e-9));
    CHECK(HvShadowNear(spotSetup.Value().faces[0].translatedOrigin.x, lightTranslated.x));
    input.lightViews = {};
    CHECK(!render::SetupHeterogeneousVolumeShadowMap(settings, input));

    // point: 면 순서 −X, +X, −Y, +Y, −Z, +Z이고 각 면 방향의 점이 그 면 uv 중앙이다.
    render::RenderLightDesc point;
    point.kind = render::RenderLightKind::Point;
    point.position = Vec3d(300.0, -200.0, 100.0);
    point.attenuationRadius = 1000.0;
    input.light = &point;
    auto pointSetup = render::SetupHeterogeneousVolumeShadowMap(settings, input);
    REQUIRE(pointSetup);
    REQUIRE(pointSetup.Value().faceCount == 6);
    const Vec3d directions[6] = {Vec3d(-1.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0),
                                 Vec3d(0.0, -1.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                                 Vec3d(0.0, 0.0, -1.0), Vec3d(0.0, 0.0, 1.0)};
    const Vec3d pointTranslated = point.position - camera;
    for (uint32 face = 0; face < 6; ++face) {
        const Vec3d projected =
            Project(pointSetup.Value().faces[face], pointTranslated + directions[face] * 100.0);
        CHECK(HvShadowNear(projected.x, 0.5) && HvShadowNear(projected.y, 0.5));
    }

    // CLOD를 끄면 계수 1이다.
    settings.continuousLod = false;
    CHECK(render::HeterogeneousVolumeShadowLodFactor(settings, pointSetup.Value(), point, nullptr,
                                                     volume, input.globalBounds,
                                                     input.globalBounds) == 1.0f);
}

// 기록 배치(머리 둘 — (r, 면 수, 플래그, 층)·(M, 면 칸 시작, 0, 0), 면마다 W 행·W⁻¹ 행·원점·평면·
// 분할)와 붙이기(광원 칸 10.y = 기록 위치, 기본 −1, 상한 넘침은 dropped·layer 없음, AVSM 면 칸
// 누적·표본 자리 한도)다.
TEST(Renderer_HeterogeneousVolumeShadowRecord) {
    SystemAllocator allocator;
    HeterogeneousVolumeShadowMapSetup setup;
    setup.faceCount = 2;
    setup.directional = true;
    setup.resolution = 128;
    setup.faces[1].translatedWorldToShadow = Mat4d::Translation(Vec3d(1.0, 2.0, 3.0));
    setup.faces[1].shadowToTranslatedWorld = Mat4d::Translation(Vec3d(-1.0, -2.0, -3.0));
    setup.faces[1].translatedOrigin = Vec3d(4.0, 5.0, 6.0);
    setup.faces[1].plane = Vector4<double>(0.0, 0.0, -1.0, 7.0);
    setup.faces[1].splitDepths = Vector4<double>(10.0, 20.0, 1.0, 2.0);
    CHECK(render::HeterogeneousVolumeShadowRecordFloat4Count(setup) == 2 + 2 * 11);
    shader::ShaderFloat4 packed[24] = {};
    render::HeterogeneousVolumeShadowRecordPlace place;
    place.layer = 3;
    render::PackHeterogeneousVolumeShadowRecord(setup, place, packed);
    CHECK(packed[0].x == 128.0f && packed[0].y == 2.0f && packed[0].z == 1.0f &&
          packed[0].w == 3.0f);
    CHECK(packed[1].x == 0.0f && packed[1].y == 0.0f && packed[1].z == 0.0f && packed[1].w == 0.0f);
    const shader::ShaderFloat4* face = packed + 2 + 11;
    CHECK(face[3].x == 1.0f && face[3].y == 2.0f && face[3].z == 3.0f && face[3].w == 1.0f);
    CHECK(face[7].x == -1.0f && face[7].z == -3.0f);
    CHECK(face[8].x == 4.0f && face[8].z == 6.0f && face[8].w == 0.0f);
    CHECK(face[9].z == -1.0f && face[9].w == 7.0f);
    CHECK(face[10].x == 10.0f && face[10].y == 20.0f && face[10].z == 1.0f && face[10].w == 2.0f);
    // AVSM 기록은 플래그 bit 1, 층 0, 둘째 머리 (M, 면 칸 시작)다.
    place.avsm = true;
    place.maxSampleCount = 8;
    place.faceSlot = 5;
    render::PackHeterogeneousVolumeShadowRecord(setup, place, packed);
    CHECK(packed[0].z == 3.0f && packed[0].w == 0.0f && packed[1].x == 8.0f &&
          packed[1].y == 5.0f && packed[1].z == 0.0f);

    // 광원 둘(칸 10.y 기본 −1)과 맵 둘이다.
    Array<shader::ShaderFloat4> lightData(allocator);
    REQUIRE(lightData.TryResize(2 * render::ForwardLightFloat4Count));
    lightData[10].y = render::ForwardLightNoHeterogeneousVolumeShadow;
    lightData[render::ForwardLightFloat4Count + 10].y =
        render::ForwardLightNoHeterogeneousVolumeShadow;
    render::HeterogeneousVolumeShadowView maps(allocator);
    render::HeterogeneousVolumeShadowMap first;
    first.lightIndex = 1;
    first.setup = setup;
    render::HeterogeneousVolumeShadowMap second;
    second.lightIndex = 0;
    second.setup.faceCount = 6;
    REQUIRE(maps.maps.TryPushBack(first));
    REQUIRE(maps.maps.TryPushBack(second));
    uint32 dropped = 0;
    // 상한: 첫 맵(24)만 들어간다.
    const usize limit = lightData.Size() + 24 + 10;
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(maps, limit, lightData, dropped));
    CHECK(dropped == 1 && lightData.Size() == 22 + 24);
    CHECK(maps.maps[0].recorded && maps.maps[0].layer == 0 && maps.maps[0].recordOffset == 22);
    CHECK(!maps.maps[1].recorded && maps.maxFaces == 2);
    CHECK(lightData[render::ForwardLightFloat4Count + 10].y == 22.0f);
    CHECK(lightData[10].y == render::ForwardLightNoHeterogeneousVolumeShadow);
    CHECK(lightData[22].w == 0.0f && lightData[22].y == 2.0f);

    // AVSM: 면 칸이 붙인 맵 순서로 쌓이고, 표본 자리(n·r²·S)가 2²⁶을 넘는 맵은 빠진다(r 2048·6면·S
    // 12 → 3억 자리).
    REQUIRE(lightData.TryResize(2 * render::ForwardLightFloat4Count));
    render::HeterogeneousVolumeShadowMap huge;
    huge.lightIndex = 0;
    huge.setup.faceCount = 6;
    huge.setup.resolution = 2048;
    maps.maps.Clear();
    REQUIRE(maps.maps.TryPushBack(first));
    REQUIRE(maps.maps.TryPushBack(huge));
    REQUIRE(maps.maps.TryPushBack(second));
    maps.avsm = true;
    maps.maxSampleCount = 8;
    dropped = 0;
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(maps, 1u << 20, lightData, dropped));
    CHECK(dropped == 0 && maps.avsmTooLarge == 1 && maps.faceSlotCount == 8);
    CHECK(maps.maps[0].recorded && maps.maps[0].faceSlot == 0 && !maps.maps[1].recorded &&
          maps.maps[2].recorded && maps.maps[2].faceSlot == 2);
    const usize secondRecord = maps.maps[2].recordOffset;
    CHECK(lightData[secondRecord].z == 2.0f && lightData[secondRecord + 1].x == 8.0f &&
          lightData[secondRecord + 1].y == 2.0f && lightData[secondRecord + 1].z == 8.0f);
    CHECK(lightData[maps.maps[0].recordOffset + 1].z == 8.0f);

    // 장치 typed buffer 상한: view 버퍼((Σn + n)·r²·(4 + S))가 넘는 맵은 빠진다(첫 맵 2·128²·16 =
    // 524288).
    REQUIRE(lightData.TryResize(2 * render::ForwardLightFloat4Count));
    dropped = 0;
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(maps, 524287, lightData, dropped));
    CHECK(!maps.maps[0].recorded && maps.maps[2].recorded && maps.maps[2].faceSlot == 0 &&
          maps.avsmTooLarge == 2 && maps.faceSlotCount == 6);
}

// Beer 보간(T₀ 앞 1, 지수 맞춤, ΔX 0, τ₀ 0, τ₁ 0), 합치기(무효·유효 조합, τ₀ max — UE 오타
// 바로잡음), 표본(경계 밖 1, 면 고르기, directional 단 고르기·fade 섞기)이다.
TEST(Renderer_HeterogeneousVolumeBeer) {
    const HeterogeneousVolumeBeerTexel fit{0.2f, 1.2f, 0.9f, 0.3f};
    CHECK(render::HeterogeneousVolumeBeerInterpolate(fit, 0.1f) == 1.0f);
    CHECK(render::HeterogeneousVolumeBeerInterpolate(fit, 0.2f) == 1.0f);
    const double expected = 0.9 * PlatformMath::Exp(-0.5 * PlatformMath::Log(3.0));
    CHECK(HvShadowNear(render::HeterogeneousVolumeBeerInterpolate(fit, 0.7f), expected, 1.0e-5));
    // T₁ 뒤는 τ₁이다.
    CHECK(HvShadowNear(render::HeterogeneousVolumeBeerInterpolate(fit, 5.0f), 0.3, 1.0e-5));
    CHECK(render::HeterogeneousVolumeBeerInterpolate({0.2f, 0.2f, 0.6f, 0.1f}, 1.0f) == 0.6f);
    CHECK(render::HeterogeneousVolumeBeerInterpolate({0.2f, 1.2f, 0.0f, 0.0f}, 1.0f) == 0.0f);
    CHECK(render::HeterogeneousVolumeBeerInterpolate({0.2f, 1.2f, 0.5f, 0.0f}, 1.0f) == 0.0f);

    const HeterogeneousVolumeBeerTexel invalid{30000.0f, 0.0f, 1.0f, 1.0f};
    const HeterogeneousVolumeBeerTexel other{0.5f, 2.0f, 0.95f, 0.1f};
    CHECK(!render::HeterogeneousVolumeBeerValid(invalid) &&
          render::HeterogeneousVolumeBeerValid(fit));
    const HeterogeneousVolumeBeerTexel keep = render::HeterogeneousVolumeBeerCombine(invalid, fit);
    CHECK(keep.t0 == fit.t0 && keep.tau1 == fit.tau1);
    CHECK(render::HeterogeneousVolumeBeerCombine(fit, invalid).t1 == fit.t1);
    const HeterogeneousVolumeBeerTexel expand = render::HeterogeneousVolumeBeerCombine(fit, other);
    CHECK(expand.t0 == 0.2f && expand.t1 == 2.0f && expand.tau0 == 0.95f && expand.tau1 == 0.1f);
    // clear 값(65504, 0, 1, 1)은 어느 거리에서도 1이다.
    CHECK(render::HeterogeneousVolumeBeerInterpolate({65504.0f, 0.0f, 1.0f, 1.0f}, 1.0e6f) == 1.0f);

    SystemAllocator allocator;
    Array<HeterogeneousVolumeBeerTexel> texels(allocator);
    // 면 하나 표본(면 행렬 = translated 그대로, 원점 0): 고른 텍셀이면 보간 값 하나, 경계 밖은
    // 1이다.
    HeterogeneousVolumeShadowMapSetup single;
    single.faceCount = 1;
    single.resolution = 2;
    single.faces[0].translatedWorldToShadow = Mat4d::Identity();
    REQUIRE(texels.TryResize(4));
    for (HeterogeneousVolumeBeerTexel& texel : texels) {
        texel = fit;
    }

    const Span<const HeterogeneousVolumeBeerTexel> fitTexels(texels.Data(), texels.Size());
    const Vec3d inside(0.5, 0.5, 0.0);
    CHECK(HvShadowNear(
        render::SampleHeterogeneousVolumeShadowReference(single, fitTexels, 2, inside),
        render::HeterogeneousVolumeBeerInterpolate(fit, static_cast<float>(inside.Length())),
        1.0e-6));
    CHECK(render::SampleHeterogeneousVolumeShadowReference(single, fitTexels, 2,
                                                           Vec3d(1.5, 0.5, 0.0)) == 1.0f);

    // point 6면: 면마다 다른 투과율, 각 면 방향의 점이 자기 면을 읽는다.
    render::RenderView view = MakeShadowView();
    render::RenderLightDesc point;
    point.kind = render::RenderLightKind::Point;
    point.position = view.cameraLocation + Vec3d(100.0, 0.0, 0.0);
    point.attenuationRadius = 1000.0;
    HeterogeneousVolumeSettings settings;
    settings.shadowResolution = 4;
    render::HeterogeneousVolumeShadowSetupInput input;
    input.view = &view;
    input.light = &point;
    auto pointSetup = render::SetupHeterogeneousVolumeShadowMap(settings, input);
    REQUIRE(pointSetup);
    const float faceValues[6] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f};
    FillFaces(texels, 4, 6, faceValues);
    const Span<const HeterogeneousVolumeBeerTexel> faceTexels(texels.Data(), texels.Size());
    const Vec3d directions[6] = {Vec3d(-1.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0),
                                 Vec3d(0.0, -1.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                                 Vec3d(0.0, 0.0, -1.0), Vec3d(0.0, 0.0, 1.0)};
    for (uint32 face = 0; face < 6; ++face) {
        const Vec3d at = Vec3d(100.0, 0.0, 0.0) + directions[face] * 200.0;
        CHECK(HvShadowNear(render::SampleHeterogeneousVolumeShadowReference(pointSetup.Value(),
                                                                            faceTexels, 24, at),
                           faceValues[face], 1.0e-6));
    }

    // directional 두 단(면 행렬은 모든 점을 영역 중앙으로, 먼 단부터 — 47.5e절 개정 516): 단
    // 고르기는 UE 루프 그대로다.
    HeterogeneousVolumeShadowMapSetup sun;
    sun.faceCount = 2;
    sun.directional = true;
    sun.resolution = 4;
    for (uint32 face = 0; face < 2; ++face) {
        sun.faces[face].translatedWorldToShadow = CenterMatrix();
        sun.faces[face].plane = Vector4<double>(0.0, 0.0, 0.0, 10.0);
    }

    sun.faces[0].splitDepths = Vector4<double>(1000.0, 5000.0, 100.0, 500.0);
    sun.faces[1].splitDepths = Vector4<double>(0.0, 1000.0, 0.0, 100.0);
    const float sunValues[2] = {0.2f, 0.6f};
    FillFaces(texels, 4, 2, sunValues);
    const Span<const HeterogeneousVolumeBeerTexel> sunTexels(texels.Data(), texels.Size());
    const auto sampleAt = [&](double depth) noexcept {
        return render::SampleHeterogeneousVolumeShadowReference(sun, sunTexels, 8,
                                                                Vec3d(depth, 0.0, 0.0));
    };
    // 점을 담는 가장 가까운 단이다(마지막 면부터 내려온다).
    CHECK(HvShadowNear(sampleAt(500.0), 0.6, 1.0e-6));
    CHECK(HvShadowNear(sampleAt(3000.0), 0.2, 1.0e-6));
    // 가까운 단 far fade(1000 − 950 = 50 < 100): α = 0.5, 먼 단과 섞는다.
    CHECK(HvShadowNear(sampleAt(950.0), 0.5 * 0.2 + 0.5 * 0.6, 1.0e-6));
    // 먼 단 near fade(1050 − 1000 = 50 < 100): α = 0.5, 가까운 단과 섞는다.
    CHECK(HvShadowNear(sampleAt(1050.0), 0.5 * 0.6 + 0.5 * 0.2, 1.0e-6));
    // 모든 far 밖이면 0면(가장 먼 단)이다.
    CHECK(HvShadowNear(sampleAt(6000.0), 0.2, 1.0e-6));
}

// 반투명 합성(47.5e절 HV6c1·HV6c2)이다: CVar 기본값·대입, 합성 자리·Beer·AVSM 카메라 맵·겹친 볼륨
// 판정(clamp), 카메라 맵 설정(중앙·방향·직교 실패·합성 끔), 기록 배치, 붙이기(광원 구역 뒤 카메라
// 구역·한도), Fog 칸, AVSM 카메라 맵(크기·M·시전 볼륨·LOD·구역·list 한도).
TEST(Renderer_HeterogeneousVolumeCameraMap) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(!volume.translucencyComposite && volume.translucencyType == 1 &&
              volume.composition == 0 && volume.refractionUseAvsm &&
              volume.refractionTransmittanceThreshold == 0.9f);
        CHECK(volume.shadowCameraDownsampleFactor == 2 && !volume.shadowUseCameraSceneDepth &&
              !volume.supportOverlappingVolumes);
    }

    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.translucency.heterogeneous_volumes", "1"},
            {"render.translucency.heterogeneous_volumes.type", "0"},
            {"render.heterogeneous_volumes.composition", "1"},
            {"render.heterogeneous_volumes.composite_with_translucency.refraction.use_avsm", "0"},
            {"render.heterogeneous_volumes.composite_with_translucency.refraction."
             "transmittance_threshold",
             "0.5"},
            {"render.heterogeneous_volumes.shadows.camera_downsample_factor", "4"},
            {"render.heterogeneous_volumes.shadows.use_camera_scene_depth", "1"},
            {"render.heterogeneous_volumes.support_overlapping_volumes", "1"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(volume.translucencyComposite && volume.translucencyType == 0 &&
              volume.composition == 1 && !volume.refractionUseAvsm &&
              volume.refractionTransmittanceThreshold == 0.5f);
        CHECK(volume.shadowCameraDownsampleFactor == 4 && volume.shadowUseCameraSceneDepth &&
              volume.supportOverlappingVolumes);
    }

    // 합성 자리: 합성이 꺼져 있으면 composition과 무관하게 반투명 뒤, 켜져 있으면
    // clamp(composition, 0, 1) = 1이 뒤다. Beer 카메라 맵은 합성 켬 ∧ clamp(종류, 0, 1) = 1이다.
    HeterogeneousVolumeSettings settings;
    CHECK(render::HeterogeneousVolumeCompositeAfterTranslucency(settings));
    CHECK(!render::HeterogeneousVolumeBeerCameraMap(settings));
    settings.translucencyComposite = true;
    CHECK(!render::HeterogeneousVolumeCompositeAfterTranslucency(settings));
    CHECK(render::HeterogeneousVolumeBeerCameraMap(settings));
    settings.composition = 5;
    CHECK(render::HeterogeneousVolumeCompositeAfterTranslucency(settings));
    settings.composition = -3;
    CHECK(!render::HeterogeneousVolumeCompositeAfterTranslucency(settings));
    settings.translucencyType = 7;
    CHECK(render::HeterogeneousVolumeBeerCameraMap(settings));
    settings.translucencyType = -1;
    CHECK(!render::HeterogeneousVolumeBeerCameraMap(settings));
    // AVSM 카메라 맵은 합성 켬 ∧ clamp(종류, 0, 1) = 0, 겹친 볼륨은 그것 ∧ 설정이다.
    CHECK(render::HeterogeneousVolumeAvsmCameraMap(settings));
    CHECK(!render::HeterogeneousVolumeOverlappingVolumes(settings));
    settings.supportOverlappingVolumes = true;
    CHECK(render::HeterogeneousVolumeOverlappingVolumes(settings));
    settings.translucencyType = 1;
    CHECK(!render::HeterogeneousVolumeAvsmCameraMap(settings));
    CHECK(!render::HeterogeneousVolumeOverlappingVolumes(settings));
    settings.translucencyComposite = false;
    settings.translucencyType = 0;
    CHECK(!render::HeterogeneousVolumeAvsmCameraMap(settings));
    CHECK(!render::HeterogeneousVolumeOverlappingVolumes(settings));
    settings.translucencyComposite = true;
    settings.translucencyType = 1;
    settings.supportOverlappingVolumes = false;
    // 카메라 축소 배율은 max(설정, 1)이다.
    settings.shadowCameraDownsampleFactor = 0;
    CHECK(render::HeterogeneousVolumeShadowCameraDownsampleFactor(settings) == 1);
    settings.shadowCameraDownsampleFactor = 2;
    CHECK(render::HeterogeneousVolumeShadowCameraDownsampleFactor(settings) == 2);
    settings.composition = 0;

    // 카메라 맵 설정: 크기는 ceil(render ÷ f), 앞 중앙이 (0.5, 0.5), 오른쪽(+Y)은 u가 크고 위(+Z)는
    // v가 작다. 원점은 카메라(translated 0)다.
    settings.downsampleFactor = 2.0f;
    const render::RenderView view = MakeShadowView();
    auto camera = render::SetupHeterogeneousVolumeCameraMap(settings, view);
    REQUIRE(camera);
    CHECK(camera.Value().width == 640 && camera.Value().height == 360);
    CHECK(!camera.Value().avsm && camera.Value().downsampleFactor == 2 &&
          camera.Value().maxSampleCount == render::HeterogeneousVolumeBeerCameraSampleCount);
    const render::HeterogeneousVolumeShadowFace& face = camera.Value().face;
    const Vec3d center = Project(face, Vec3d(1000.0, 0.0, 0.0));
    CHECK(HvShadowNear(center.x, 0.5, 1.0e-9) && HvShadowNear(center.y, 0.5, 1.0e-9));
    CHECK(Project(face, Vec3d(1000.0, 300.0, 0.0)).x > 0.5);
    CHECK(Project(face, Vec3d(1000.0, 0.0, 300.0)).y < 0.5);
    CHECK(face.translatedOrigin.x == 0.0 && face.translatedOrigin.y == 0.0 &&
          face.translatedOrigin.z == 0.0);
    // 90° 수평 시야의 오른쪽 끝은 u = 1이다.
    CHECK(HvShadowNear(Project(face, Vec3d(1000.0, 1000.0, 0.0)).x, 1.0, 1.0e-9));

    // 직교 view는 만들지 않는다(47.5e절 결정).
    render::ViewDesc orthoDesc;
    orthoDesc.id = render::ViewId{SlotHandle{0, 1}};
    orthoDesc.projection = render::ViewProjection::Orthographic;
    orthoDesc.orthoWidth = 1000.0;
    orthoDesc.renderSize = IntVec2(1280, 720);
    orthoDesc.bufferSize = IntVec2(1280, 720);
    auto orthoView = render::MakeRenderView(orthoDesc);
    REQUIRE(orthoView);
    const render::RenderView& ortho = orthoView.Value();
    CHECK(!render::SetupHeterogeneousVolumeCameraMap(settings, ortho));

    SystemAllocator allocator;
    render::HeterogeneousVolumeShadowView maps(allocator);
    render::HeterogeneousVolumeView noVolumes(allocator);
    REQUIRE(render::BuildHeterogeneousVolumeCameraMap(settings, ortho, noVolumes, true, maps));
    CHECK(!maps.cameraWanted && maps.cameraSetupFailures == 1);
    // HV를 그리지 않는 view·합성 끔은 만들지 않는다.
    REQUIRE(render::BuildHeterogeneousVolumeCameraMap(settings, view, noVolumes, false, maps));
    CHECK(!maps.cameraWanted && maps.cameraSetupFailures == 0);
    settings.translucencyComposite = false;
    REQUIRE(render::BuildHeterogeneousVolumeCameraMap(settings, view, noVolumes, true, maps));
    CHECK(!maps.cameraWanted);
    settings.translucencyComposite = true;
    REQUIRE(render::BuildHeterogeneousVolumeCameraMap(settings, view, noVolumes, true, maps));
    CHECK(maps.cameraWanted && maps.camera.width == 640 && maps.camera.height == 360);
    // Beer 카메라 맵은 시전 볼륨을 붙이지 않는다.
    CHECK(maps.cameraCasterCount == 0 && maps.casters.IsEmpty());

    // 기록: 머리 (w, 1, AVSM | 카메라, h)와 (2, 광원 r, Σn, 광원 M), 면 하나다.
    shader::ShaderFloat4 packed[render::HeterogeneousVolumeCameraRecordFloat4Count] = {};
    render::PackHeterogeneousVolumeCameraRecord(maps.camera, 128, 3, 8, packed);
    CHECK(render::HeterogeneousVolumeCameraRecordFloat4Count == 13);
    CHECK(packed[0].x == 640.0f && packed[0].y == 1.0f && packed[0].z == 6.0f &&
          packed[0].w == 360.0f);
    CHECK(packed[1].x == 2.0f && packed[1].y == 128.0f && packed[1].z == 3.0f &&
          packed[1].w == 8.0f);
    CHECK(packed[2 + 8].x == 0.0f && packed[2 + 8].y == 0.0f && packed[2 + 8].z == 0.0f);

    // 붙이기: 광원 맵이 없으면 카메라 구역이 버퍼 시작(광원 구역 0)이고 원소는 w·h·(4 + 8)다.
    Array<shader::ShaderFloat4> lightData(allocator);
    REQUIRE(lightData.TryResize(render::ForwardLightFloat4Count));
    uint32 dropped = 0;
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(maps, 1u << 24, lightData, dropped));
    CHECK(maps.cameraRecordOffset == static_cast<int32>(render::ForwardLightFloat4Count) &&
          maps.cameraTooLarge == 0);
    CHECK(lightData.Size() == render::ForwardLightFloat4Count + 13);
    CHECK(render::HeterogeneousVolumeAvsmLightRegionElements(maps) == 0);
    CHECK(render::HeterogeneousVolumeAvsmViewElements(maps) == 640ull * 360ull * 12ull);
    CHECK(lightData[render::ForwardLightFloat4Count + 1].y == 0.0f &&
          lightData[render::ForwardLightFloat4Count + 1].z == 0.0f);

    // Fog 칸: (기록 위치, 1/(f·ceil((render + min) ÷ f)), 문턱 — 굴절 AVSM 끄면 0)이다.
    shader::ShaderFloat4 onTranslucent =
        render::HeterogeneousVolumeOnTranslucentConstants(settings, view, maps);
    CHECK(onTranslucent.x == static_cast<float>(render::ForwardLightFloat4Count));
    CHECK(HvShadowNear(onTranslucent.y, 1.0 / 1280.0, 1.0e-9) &&
          HvShadowNear(onTranslucent.z, 1.0 / 720.0, 1.0e-9) && onTranslucent.w == 0.9f);
    // 픽셀 중앙(640, 360)은 UV (0.5, 0.5)다.
    CHECK(HvShadowNear(640.0 * onTranslucent.y, 0.5, 1.0e-6) &&
          HvShadowNear(360.0 * onTranslucent.z, 0.5, 1.0e-6));
    settings.refractionUseAvsm = false;
    CHECK(render::HeterogeneousVolumeOnTranslucentConstants(settings, view, maps).w == 0.0f);
    settings.refractionUseAvsm = true;

    // AVSM 광원 맵(r 128·면 2·M 8 — S 12)이 있으면 카메라 구역은 128²·2·16 원소 뒤다.
    HeterogeneousVolumeShadowMapSetup lightSetup;
    lightSetup.faceCount = 2;
    lightSetup.resolution = 128;
    render::HeterogeneousVolumeShadowMap lightMap;
    lightMap.lightIndex = 0;
    lightMap.setup = lightSetup;
    REQUIRE(maps.maps.TryPushBack(lightMap));
    maps.avsm = true;
    maps.resolution = 128;
    maps.maxSampleCount = 8;
    REQUIRE(lightData.TryResize(render::ForwardLightFloat4Count));
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(maps, 1u << 24, lightData, dropped));
    CHECK(maps.maps[0].recorded &&
          maps.cameraRecordOffset ==
              static_cast<int32>(render::ForwardLightFloat4Count + 2 + 2 * 11));
    CHECK(render::HeterogeneousVolumeAvsmLightRegionElements(maps) ==
          128ull * 128ull * 2ull * 16ull);
    CHECK(render::HeterogeneousVolumeAvsmViewElements(maps) ==
          128ull * 128ull * 2ull * 16ull + 640ull * 360ull * 12ull);
    const usize cameraAt = static_cast<usize>(maps.cameraRecordOffset);
    CHECK(lightData[cameraAt + 1].y == 128.0f && lightData[cameraAt + 1].z == 2.0f &&
          lightData[cameraAt + 1].w == 8.0f);

    // 한도: view 버퍼 전체가 장치 상한을 넘으면 카메라 기록을 붙이지 않는다(Fog 칸 0).
    REQUIRE(lightData.TryResize(render::ForwardLightFloat4Count));
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(
        maps, 128u * 128u * 2u * 16u + 640u * 360u * 12u - 1u, lightData, dropped));
    CHECK(maps.maps[0].recorded && maps.cameraRecordOffset == -1 && maps.cameraTooLarge == 1);
    onTranslucent = render::HeterogeneousVolumeOnTranslucentConstants(settings, view, maps);
    CHECK(onTranslucent.x == 0.0f && onTranslucent.y == 0.0f && onTranslucent.w == 0.0f);

    // AVSM 카메라 맵(47.5e절 HV6c2): 크기 ceil(render ÷ 카메라 배율), M_cam = 표본 수 상한이다(HV
    // 축소 배율과 무관).
    settings.translucencyType = 0;
    settings.shadowCameraDownsampleFactor = 4;
    settings.shadowMaxSampleCount = 16;
    auto avsmCamera = render::SetupHeterogeneousVolumeCameraMap(settings, view);
    REQUIRE(avsmCamera);
    CHECK(avsmCamera.Value().avsm && avsmCamera.Value().width == 320 &&
          avsmCamera.Value().height == 180 && avsmCamera.Value().downsampleFactor == 4 &&
          avsmCamera.Value().maxSampleCount == 16);
    CHECK(HvShadowNear(Project(avsmCamera.Value().face, Vec3d(1000.0, 0.0, 0.0)).x, 0.5, 1.0e-9));

    // 시전 볼륨은 view 목록 전체(castShadow 끔 포함)를 목록 순서로 광원 시전 볼륨 뒤에 붙인다.
    render::HeterogeneousVolumeView volumes(allocator);
    render::HeterogeneousVolumeViewItem nearItem;
    nearItem.row = 4;
    nearItem.desc.voxelResolution = IntVec3(64, 64, 64);
    nearItem.desc.castShadow = false;
    nearItem.worldBounds = HeterogeneousVolumeBounds{
        Vec3d(1000.0, 0.0, 0.0), Vec3d(100.0, 100.0, 100.0), PlatformMath::Sqrt(3.0) * 100.0};
    render::HeterogeneousVolumeViewItem farItem = nearItem;
    farItem.row = 2;
    farItem.desc.castShadow = true;
    farItem.worldBounds.origin = Vec3d(30000.0, 0.0, 0.0);
    REQUIRE(volumes.volumes.TryPushBack(nearItem));
    REQUIRE(volumes.volumes.TryPushBack(farItem));
    REQUIRE(maps.casters.TryResize(1));
    maps.cameraCasterCount = 0;
    REQUIRE(render::BuildHeterogeneousVolumeCameraMap(settings, view, volumes, true, maps));
    CHECK(maps.cameraWanted && maps.camera.avsm && maps.camera.width == 320);
    CHECK(maps.cameraCasterOffset == 1 && maps.cameraCasterCount == 2 && maps.casters.Size() == 3);
    CHECK(maps.casters[1].row == 4 && maps.casters[2].row == 2);
    // LOD 계수(UE CalcLOD 원근 갈래 식 그대로): 64 ÷ 덮는 픽셀 = 64·거리·픽셀 폭 ÷ 200, 픽셀 폭 =
    // tan(atan(1 ÷ P₀₀) ÷ 2) ÷ (w·0.5 ÷ f)이다.
    const double pixelWidth = PlatformMath::Tan(math::Pi<double> / 8.0) / (320.0 * 0.5 / 4.0);
    const double nearDistance = 1000.0 - PlatformMath::Sqrt(3.0) * 100.0;
    CHECK(
        HvShadowNear(maps.casters[1].lodFactor, 64.0 * nearDistance * pixelWidth / 200.0, 1.0e-4));
    // 먼 볼륨은 MaxLOD(6)에서 자른다.
    CHECK(HvShadowNear(maps.casters[2].lodFactor, 64.0, 1.0e-4));
    CHECK(HvShadowNear(render::HeterogeneousVolumeCameraLodFactor(
                           settings, maps.camera, view, nearItem.desc, nearItem.worldBounds),
                       maps.casters[1].lodFactor, 1.0e-6));
    settings.continuousLod = false;
    CHECK(render::HeterogeneousVolumeCameraLodFactor(settings, maps.camera, view, nearItem.desc,
                                                     nearItem.worldBounds) == 1.0f);
    settings.continuousLod = true;
    // 다시 부르면 앞 호출이 붙인 카메라 시전 볼륨을 뗀다.
    REQUIRE(render::BuildHeterogeneousVolumeCameraMap(settings, view, volumes, true, maps));
    CHECK(maps.cameraCasterOffset == 1 && maps.cameraCasterCount == 2 && maps.casters.Size() == 3);

    // 기록 둘째 머리 x = M_cam(16), 카메라 구역은 w·h·(4 + S(16) = 20)이다.
    maps.maps.Clear();
    maps.avsm = false;
    REQUIRE(lightData.TryResize(render::ForwardLightFloat4Count));
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(maps, 1u << 24, lightData, dropped));
    CHECK(maps.cameraRecordOffset == static_cast<int32>(render::ForwardLightFloat4Count));
    CHECK(lightData[render::ForwardLightFloat4Count].x == 320.0f &&
          lightData[render::ForwardLightFloat4Count].w == 180.0f &&
          lightData[render::ForwardLightFloat4Count + 1].x == 16.0f);
    CHECK(render::HeterogeneousVolumeAvsmViewElements(maps) == 320ull * 180ull * 24ull);
    // 시전 볼륨 list(2·w·h·M = 1843200)가 장치 상한을 넘으면 붙이지 않는다(view 버퍼 1382400은
    // 맞아도).
    REQUIRE(lightData.TryResize(render::ForwardLightFloat4Count));
    REQUIRE(render::AppendHeterogeneousVolumeShadowRecords(maps, 1500000u, lightData, dropped));
    CHECK(maps.cameraRecordOffset == -1 && maps.cameraTooLarge == 1);
}

} // namespace rocks::test
