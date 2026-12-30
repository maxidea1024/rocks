#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/PathTracing.h>
#include <Renderer/PathTracingGpu.h>
#include <Renderer/PathTracingHistory.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <Shared/RaySceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS11b PathTracing 골격 시험이다(Docs/Design/Renderer 35.2절 — UE PathTracingInvalidate·대화형
// 리셋· FPathTracingConfig::IsDifferent): 리셋 규칙(처음·장면 무효화·카메라 각 0.18°·위치 0.001 cm
// 경계·투영· 사각형·설정·cut·강제), 표본 진행과 상한, 렌더러 장면 무효화 카운터(변경 있는
// packet만), 장치가 못 하는 PathTracing view는 그리지 않고(Unsupported) Error 한 번, 같은 packet의
// Raster view는 그대로. RayScene 10장 PT1: 설정, 그리는 view의 목록, 이력, 띠.
using namespace rocks;

namespace path_tracing_tests_file {

namespace {

constexpr char UnsupportedError[] =
    "Path traced view {Index}:{Generation} is not rendered: {Reason}";

class PathTracingErrorCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors +=
            event.level == LogLevel::Error && event.messageTemplate == StringView(UnsupportedError)
                ? 1u
                : 0u;
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// view Z 축으로 degrees만큼 돈 회전(translated world → view)이다.
Mat4d RotationAboutViewAxis(double degrees) noexcept {
    const double radians = math::DegreesToRadians(degrees);
    Mat4d out = Mat4d::Identity();
    out.At(0, 0) = math::Cos(radians);
    out.At(0, 1) = -math::Sin(radians);
    out.At(1, 0) = math::Sin(radians);
    out.At(1, 1) = math::Cos(radians);
    return out;
}

render::PathTracingFrame BaseFrame() noexcept {
    render::PathTracingFrame frame;
    frame.sceneInvalidation = 7;
    frame.cameraLocation = Vec3d(100.0, 0.0, 0.0);
    frame.viewRectMin = IntVec2(0, 0);
    frame.renderSize = IntVec2(64, 64);
    frame.settings.samplesPerPixel = 16;
    return frame;
}

bool ResetsAfter(const render::PathTracingFrame& next) noexcept {
    render::PathTracingAccumulation accumulation;
    (void)render::AdvancePathTracingAccumulation(accumulation, BaseFrame());
    return render::PathTracingShouldReset(accumulation, next);
}

} // namespace

// 같은 입력이면 리셋하지 않고, 각 입력이 문턱을 넘으면 리셋한다(카메라 각 0.18°·위치 0.001 cm는 UE
// IsLargeCameraMovement 문턱 — 경계 안쪽은 그대로).
TEST(PathTracing_ResetRules) {
    render::PathTracingAccumulation fresh;
    CHECK(render::PathTracingShouldReset(fresh, BaseFrame()));
    CHECK(!ResetsAfter(BaseFrame()));

    render::PathTracingFrame frame = BaseFrame();
    frame.sceneInvalidation = 8;
    CHECK(ResetsAfter(frame));

    frame = BaseFrame();
    frame.translatedWorldToView = RotationAboutViewAxis(0.17);
    CHECK(!ResetsAfter(frame));
    frame.translatedWorldToView = RotationAboutViewAxis(0.19);
    CHECK(ResetsAfter(frame));

    frame = BaseFrame();
    frame.cameraLocation = Vec3d(100.0009, 0.0, 0.0);
    CHECK(!ResetsAfter(frame));
    frame.cameraLocation = Vec3d(100.0011, 0.0, 0.0);
    CHECK(ResetsAfter(frame));

    frame = BaseFrame();
    frame.viewToClipNoJitter.At(0, 0) = 1.5;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.viewRectMin = IntVec2(1, 0);
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.renderSize = IntVec2(64, 32);
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.samplesPerPixel = 32;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.maxBounces = 4;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.approximateCaustics = false;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.maxTransparentLayers = 3;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.maxSubsurfaceBounces = 8;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.subsurfaceGuidingRatio = 0.25f;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.energyConservation = false;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.decalRoughnessCutoff = 0.5f;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.skyLightSampling = false;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.adaptiveErrorThreshold = 0.001f;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.maxPathIntensity = 8.0f;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.emissiveMaterials = false;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.parts.indirectVolume = false;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.settings.lens.focusDistance = 100.0f;
    CHECK(ResetsAfter(frame));
    // 늦게 준비된 메시나 머티리얼이 들어왔다.
    frame = BaseFrame();
    frame.contents = 5;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.cut = true;
    CHECK(ResetsAfter(frame));
    frame = BaseFrame();
    frame.forceReset = true;
    CHECK(ResetsAfter(frame));

    // 후처리 설정이 누적 설정이 된다.
    render::PostSettings post;
    post.pathTracing.samplesPerPixel = 5;
    post.pathTracing.maxBounces = 3;
    post.pathTracing.maxPathIntensity = 8.0f;
    post.pathTracing.emissiveMaterials = false;
    post.pathTracing.parts.specular = false;
    const render::PathTracingSettings settings = render::PathTracingSettingsOf(post);
    CHECK(settings.samplesPerPixel == 5 && settings.maxBounces == 3);
    CHECK(settings.maxPathIntensity == 8.0f && !settings.emissiveMaterials);
    CHECK(settings.parts == post.pathTracing.parts);
}

// 시스템 설정이 있으면 view의 값보다 먼저다. 표본 수는 0도 view의 것이고, 튕김 수와 상한은 0이
// 값이다.
TEST(PathTracing_SystemSettingsOverrideTheView) {
    render::PostSettings post;
    post.pathTracing.samplesPerPixel = 5;
    post.pathTracing.maxBounces = 3;
    post.pathTracing.maxPathIntensity = 8.0f;
    render::PathTracingSystemSettings system;
    system.samplesPerPixel = 0;
    system.maxBounces = 0;
    system.filterWidth = 1.0f;
    system.maxPathIntensity = 0.0f;
    system.emissiveMaterials = 0;
    system.approximateCaustics = false;
    system.maxTransparentLayers = 0;
    system.maxSubsurfaceBounces = 0;
    system.subsurfaceGuidingRatio = 0.25f;
    system.decalRoughnessCutoff = 0.75f;
    system.skyLightSampling = false;
    CHECK(render::PathTracingSettingsOf(post, system).energyConservation);
    system.energyConservation = false;
    render::PathTracingSettings settings = render::PathTracingSettingsOf(post, system);
    CHECK(!settings.energyConservation);
    CHECK(settings.samplesPerPixel == 5 && settings.maxBounces == 0);
    CHECK(settings.filterWidth == 1.0f && settings.maxPathIntensity == 0.0f);
    CHECK(!settings.emissiveMaterials);
    CHECK(!settings.approximateCaustics && settings.maxTransparentLayers == 0);
    CHECK(settings.maxSubsurfaceBounces == 0 && settings.subsurfaceGuidingRatio == 0.25f);
    CHECK(settings.decalRoughnessCutoff == 0.75f && !settings.skyLightSampling);
    // 끈 적응 표본의 문턱은 누적을 다시 시작하게 하지 않는다.
    system.adaptiveErrorThreshold = 0.25f;
    CHECK(render::PathTracingSettingsOf(post, system) == settings);
    system.adaptiveSampling = true;
    CHECK(render::PathTracingSettingsOf(post, system).adaptiveErrorThreshold == 0.25f);
    // 잡음 제거는 다 쌓은 그림에 하므로 설정에 들지 않는다.
    CHECK(render::PathTracingDenoiserEnabled(post, system));
    system.denoiser = 0;
    CHECK(!render::PathTracingDenoiserEnabled(post, system));
    post.pathTracing.denoiser = false;
    system.denoiser = -1;
    CHECK(!render::PathTracingDenoiserEnabled(post, system));
    system.denoiser = 1;
    CHECK(render::PathTracingDenoiserEnabled(post, system));
    system.samplesPerPixel = 64;
    system.maxBounces = -1;
    system.maxPathIntensity = -1.0f;
    system.emissiveMaterials = 1;
    post.pathTracing.emissiveMaterials = false;
    settings = render::PathTracingSettingsOf(post, system);
    CHECK(settings.samplesPerPixel == 64 && settings.maxBounces == 3);
    CHECK(settings.maxPathIntensity == 8.0f && settings.emissiveMaterials);
}

namespace {

// 초점 2 m, f/2, 화각 90도의 경로 추적 view다. 센서의 폭이 20 cm라 초점 길이가 10 cm다.
render::ViewDesc LensView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.renderMode = render::RenderMode::PathTracing;
    desc.renderSize = desc.bufferSize = desc.outputSize = IntVec2(64, 64);
    desc.post.pathTracing.referenceDepthOfField = true;
    desc.post.cameraFstop = 2.0f;
    desc.post.depthOfField.focalDistance = 200.0f;
    desc.post.depthOfField.sensorWidth = 200.0f;
    return desc;
}

render::RenderView ViewFrom(const render::ViewDesc& desc) noexcept {
    return render::MakeRenderView(desc).Value();
}

} // namespace

// 렌즈의 세로 반지름은 초점 길이 ÷ f-stop ÷ 2이고, 가로는 그것을 squeeze로 나눈 것이다(11.3절).
TEST(PathTracing_LensFollowsTheCamera) {
    render::PathTracingLens lens = render::PathTracingLensOf(ViewFrom(LensView()));
    CHECK(math::Abs(lens.radius[0] - 2.5f) < 1.0e-4f && math::Abs(lens.radius[1] - 2.5f) < 1.0e-4f);
    CHECK(lens.focusDistance == 200.0f && lens.petzvalStrength == 0.0f);
    render::ViewDesc wide = LensView();
    wide.post.depthOfField.squeezeFactor = 2.0f;
    wide.post.depthOfField.petzvalBokeh = 3.0f;
    wide.post.depthOfField.petzvalBokehFalloff = 2.0f;
    wide.post.depthOfField.petzvalExclusionBoxExtents[0] = 0.25f;
    wide.post.depthOfField.petzvalExclusionBoxExtents[1] = 0.5f;
    wide.post.depthOfField.petzvalExclusionBoxRadius = 1.0f;
    lens = render::PathTracingLensOf(ViewFrom(wide));
    CHECK(math::Abs(lens.radius[1] - 5.0f) < 1.0e-4f && math::Abs(lens.radius[0] - 2.5f) < 1.0e-4f);
    CHECK(lens.petzvalStrength == 3.0f && lens.petzvalFalloff == 2.0f);
    CHECK(lens.petzvalBoxExtents[0] == 0.25f && lens.petzvalBoxExtents[1] == 0.5f &&
          lens.petzvalBoxRadius == 0.25f);
}

// 렌즈에서 쏘는 view는 후처리의 피사계 심도를 그리지 않는다. 렌즈로 그릴 수 없는 view는 전처럼
// 후처리가 그린다.
TEST(PathTracing_LensReplacesThePostDepthOfField) {
    const render::RenderView traced = ViewFrom(LensView());
    CHECK(render::ReferenceDepthOfFieldEnabled(traced) && !render::DepthOfFieldEnabled(traced));
    CHECK(render::MakeCircleDepthOfField(traced).radius == 0.0f);

    void (*const kept[])(render::ViewDesc&) = {
        [](render::ViewDesc& d) noexcept { d.renderMode = render::RenderMode::Raster; },
        [](render::ViewDesc& d) noexcept { d.post.pathTracing.referenceDepthOfField = false; },
        [](render::ViewDesc& d) noexcept {
            d.post.depthOfField.focalDistance = 0.0f;
            d.post.depthOfField.depthBlurRadius = 4.0f;
        }};
    for (const auto mutate : kept) {
        render::ViewDesc desc = LensView();
        mutate(desc);
        const render::RenderView view = ViewFrom(desc);
        CHECK(!render::ReferenceDepthOfFieldEnabled(view) && render::DepthOfFieldEnabled(view));
        CHECK(render::PathTracingLensOf(view) == render::PathTracingLens{});
    }

    void (*const off[])(render::ViewDesc&) = {
        [](render::ViewDesc& d) noexcept { d.depthOfField = false; },
        [](render::ViewDesc& d) noexcept { d.visualizeDepthOfField = true; },
        [](render::ViewDesc& d) noexcept { d.post.depthOfField.enabled = false; }};
    for (const auto mutate : off) {
        render::ViewDesc desc = LensView();
        mutate(desc);
        const render::RenderView view = ViewFrom(desc);
        CHECK(!render::ReferenceDepthOfFieldEnabled(view) && !render::DepthOfFieldEnabled(view));
    }
}

TEST(PathTracing_SystemSettingsFromCVars) {
    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const assignments[][2] = {{"render.path_tracing.enabled", "false"},
                                          {"render.path_tracing.samples_per_pixel", "128"},
                                          {"render.path_tracing.max_bounces", "6"},
                                          {"render.path_tracing.filter_width", "1.5"},
                                          {"render.path_tracing.max_path_intensity", "10"},
                                          {"render.path_tracing.emissive_materials", "0"},
                                          {"render.path_tracing.reference_depth_of_field", "1"},
                                          {"render.path_tracing.approximate_caustics", "false"},
                                          {"render.path_tracing.max_transparent_layers", "3"},
                                          {"render.path_tracing.max_subsurface_bounces", "0"},
                                          {"render.path_tracing.subsurface_guiding_ratio", "1"},
                                          {"render.path_tracing.decal_roughness_cutoff", "0.5"},
                                          {"render.path_tracing.sky_light_sampling", "false"},
                                          {"render.path_tracing.energy_conservation", "false"},
                                          {"render.path_tracing.reference_atmosphere", "1"},
                                          {"render.path_tracing.atmosphere_ground", "true"},
                                          {"render.path_tracing.analytic_transmittance", "false"},
                                          {"render.path_tracing.max_volume_steps", "32"},
                                          {"render.path_tracing.fog_density_clamp", "2"},
                                          {"render.path_tracing.volume_light_sampling", "false"},
                                          {"render.path_tracing.heterogeneous_voxel_size", "8"},
                                          {"render.path_tracing.reference_clouds", "false"},
                                          {"render.path_tracing.cloud_map_resolution", "64"},
                                          {"render.path_tracing.cloud_map_samples", "16"},
                                          {"render.path_tracing.cloud_multiple_scattering", "0"},
                                          {"render.path_tracing.cloud_roughness_cutoff", "0.25"},
                                          {"render.path_tracing.adaptive_sampling", "true"},
                                          {"render.path_tracing.adaptive_error_threshold", "0.5"},
                                          {"render.path_tracing.denoiser", "0"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    const char* const refused[][2] = {{"render.path_tracing.samples_per_pixel", "-2"},
                                      {"render.path_tracing.max_bounces", "-2"},
                                      {"render.path_tracing.filter_width", "-1"},
                                      {"render.path_tracing.max_path_intensity", "-2"},
                                      {"render.path_tracing.emissive_materials", "2"},
                                      {"render.path_tracing.reference_depth_of_field", "-2"},
                                      {"render.path_tracing.max_transparent_layers", "-1"},
                                      {"render.path_tracing.max_transparent_layers", "65"},
                                      {"render.path_tracing.max_subsurface_bounces", "-1"},
                                      {"render.path_tracing.max_subsurface_bounces", "4097"},
                                      {"render.path_tracing.subsurface_guiding_ratio", "-0.1"},
                                      {"render.path_tracing.subsurface_guiding_ratio", "1.1"},
                                      {"render.path_tracing.decal_roughness_cutoff", "-0.1"},
                                      {"render.path_tracing.decal_roughness_cutoff", "1.1"},
                                      {"render.path_tracing.adaptive_error_threshold", "0"},
                                      {"render.path_tracing.reference_atmosphere", "2"},
                                      {"render.path_tracing.max_volume_steps", "0"},
                                      {"render.path_tracing.max_volume_steps", "65537"},
                                      {"render.path_tracing.fog_density_clamp", "0.5"},
                                      {"render.path_tracing.fog_density_clamp", "257"},
                                      {"render.path_tracing.heterogeneous_voxel_size", "0"},
                                      {"render.path_tracing.heterogeneous_voxel_size", "101"},
                                      {"render.path_tracing.cloud_map_resolution", "15"},
                                      {"render.path_tracing.cloud_map_resolution", "2049"},
                                      {"render.path_tracing.cloud_map_samples", "0"},
                                      {"render.path_tracing.cloud_map_samples", "1025"},
                                      {"render.path_tracing.cloud_multiple_scattering", "-1"},
                                      {"render.path_tracing.cloud_multiple_scattering", "3"},
                                      {"render.path_tracing.cloud_roughness_cutoff", "-0.1"},
                                      {"render.path_tracing.cloud_roughness_cutoff", "1.1"},
                                      {"render.path_tracing.denoiser", "2"}};
    for (const auto& assignment : refused) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::PathTracingSystemSettings settings =
        render::RendererSystemSettingsFromCVars().pathTracing;
    CHECK(!settings.enabled && settings.samplesPerPixel == 128 && settings.maxBounces == 6);
    CHECK(settings.filterWidth == 1.5f && settings.maxPathIntensity == 10.0f);
    CHECK(!settings.approximateCaustics && settings.maxTransparentLayers == 3);
    CHECK(settings.maxSubsurfaceBounces == 0 && settings.subsurfaceGuidingRatio == 1.0f);
    CHECK(settings.decalRoughnessCutoff == 0.5f && !settings.skyLightSampling);
    CHECK(settings.emissiveMaterials == 0 && settings.referenceDepthOfField == 1);
    CHECK(settings.adaptiveSampling && settings.adaptiveErrorThreshold == 0.5f);
    CHECK(settings.denoiser == 0 && !settings.energyConservation);
    CHECK(settings.referenceAtmosphere == 1 && settings.atmosphereGround);
    CHECK(!settings.analyticTransmittance && settings.maxVolumeSteps == 32);
    CHECK(settings.fogDensityClamp == 2.0f && settings.heterogeneousVoxelSize == 8.0f);
    CHECK(!settings.referenceClouds && settings.cloudMapResolution == 64);
    CHECK(settings.cloudMapSamples == 16 && settings.cloudMultipleScattering == 0);
    CHECK(settings.cloudRoughnessCutoff == 0.25f && !settings.volumeLightSampling);
    const render::PathTracingSettings traced =
        render::PathTracingSettingsOf(render::PostSettings{}, settings);
    CHECK(traced.referenceAtmosphere && traced.atmosphereGround && !traced.analyticTransmittance);
    CHECK(traced.maxVolumeSteps == 32 && traced.fogDensityClamp == 2.0f);
    CHECK(traced.heterogeneousVoxelSize == 8.0f);
    CHECK(!traced.referenceClouds && traced.cloudMapResolution == 64);
    CHECK(traced.cloudMapSamples == 16 && !traced.volumeLightSampling);
}

// 알파를 전파하는 view가 가린 비율을 모으고, 볼륨은 primitive holdout까지 켜야 가리기만
// 한다(13.12절).
TEST(PathTracing_HoldoutFollowsTheViewFlags) {
    using Holdout = render::PathTracingHoldoutSettings;
    CHECK(render::PathTracingHoldoutOf(0, true) == Holdout{});
    Holdout alone;
    alone.active = true;
    CHECK(render::PathTracingHoldoutOf(render::ViewFlagPropagateAlpha, true) == alone);

    struct Case {
        uint32 flag;
        bool heterogeneous;
        bool Holdout::* held;
    };

    const Case cases[] = {{render::ViewFlagHeightFogHoldout, false, &Holdout::fog},
                          {render::ViewFlagSkyAtmosphereHoldout, false, &Holdout::atmosphere},
                          {render::ViewFlagVolumetricCloudHoldout, false, &Holdout::clouds},
                          {0, true, &Holdout::heterogeneous}};
    for (const Case& one : cases) {
        CHECK(render::PathTracingHoldoutOf(render::ViewFlagPropagateAlpha | one.flag,
                                           one.heterogeneous) == alone);
        Holdout expected = alone;
        expected.*one.held = true;
        CHECK(render::PathTracingHoldoutOf(render::ViewFlagPropagateAlpha |
                                               render::ViewFlagPrimitiveAlphaHoldout | one.flag,
                                           one.heterogeneous) == expected);
        // holdout이 바뀌면 누적을 다시 시작한다.
        render::PathTracingSettings settings;
        render::PathTracingSettings held;
        held.holdout.*one.held = true;
        CHECK(!(settings == held));
    }
}

// 볼륨과 local 광원이 모두 있고 설정을 켠 view만 광선 위에서 광원을 고른다(13.10절).
TEST(PathTracing_SegmentLightsNeedVolumesAndLocalLights) {
    render::PathTracingSettings settings;
    render::PathTracingVolumes volumes;
    CHECK(!render::PathTracingSamplesSegmentLights(settings, volumes, 1));
    bool render::PathTracingVolumes::* const kinds[] = {
        &render::PathTracingVolumes::fog, &render::PathTracingVolumes::atmosphere,
        &render::PathTracingVolumes::heterogeneous, &render::PathTracingVolumes::clouds};
    for (const auto kind : kinds) {
        volumes = render::PathTracingVolumes{};
        volumes.*kind = true;
        CHECK(render::PathTracingSamplesSegmentLights(settings, volumes, 1));
        CHECK(!render::PathTracingSamplesSegmentLights(settings, volumes, 0));
    }

    settings.volumeLightSampling = false;
    CHECK(!render::PathTracingSamplesSegmentLights(settings, volumes, 1));
}

// 구름의 다중 산란 방식이 octave를 쓰는지와 거친 경로에서 끊는지를 정한다(13.9절).
TEST(PathTracing_CloudMultipleScatteringModes) {
    render::PathTracingSystemSettings system;
    system.cloudRoughnessCutoff = 0.25f;
    const auto settingsOf = [&system](int32 mode) noexcept {
        system.cloudMultipleScattering = mode;
        return render::PathTracingSettingsOf(render::PostSettings{}, system);
    };
    CHECK(!settingsOf(0).cloudOctaves && settingsOf(0).cloudRoughnessCutoff == 0.25f);
    CHECK(settingsOf(1).cloudOctaves && settingsOf(1).cloudRoughnessCutoff == 0.25f);
    CHECK(!settingsOf(2).cloudOctaves && settingsOf(2).cloudRoughnessCutoff == 1.0f);
}

// 반투명한 구획이 있는 장면만 지나갈 여유를 더한다(10.13.2절).
TEST(PathTracing_TranslucentScenesTraceMore) {
    render::PathTracingSettings settings;
    settings.maxBounces = 4;
    settings.maxTransparentLayers = 8;
    CHECK(render::PathTracingTraceCount(settings, false, false) == 5);
    CHECK(render::PathTracingTraceCount(settings, true, false) == 13);
    settings.maxTransparentLayers = 0;
    CHECK(render::PathTracingTraceCount(settings, true, false) == 5);
    settings.maxBounces = 0;
    CHECK(render::PathTracingTraceCount(settings, false, false) == 1);
}

// 표면 아래를 걷는 장면은 나온 자리를 비출 한 번을 더한다. 걷지 않는 설정이면 더하지
// 않는다(12.5절).
TEST(PathTracing_SubsurfaceScenesTraceOnceMore) {
    render::PathTracingSettings settings;
    settings.maxBounces = 4;
    settings.maxTransparentLayers = 8;
    CHECK(render::PathTracingWalksBelowSurfaces(settings, true));
    CHECK(!render::PathTracingWalksBelowSurfaces(settings, false));
    CHECK(render::PathTracingTraceCount(settings, false, true) == 6);
    CHECK(render::PathTracingTraceCount(settings, true, true) == 14);
    settings.maxSubsurfaceBounces = 0;
    CHECK(!render::PathTracingWalksBelowSurfaces(settings, true));
    CHECK(render::PathTracingTraceCount(settings, false, true) == 5);
    settings.maxSubsurfaceBounces = 1;
    settings.maxBounces = 0;
    CHECK(!render::PathTracingWalksBelowSurfaces(settings, true));
    CHECK(render::PathTracingTraceCount(settings, false, true) == 1);
}

// 유리의 에너지 테이블은 유리나 물이 있고 설정이 켜져 있을 때만 쓴다(12.6절).
TEST(PathTracing_OnlyGlassScenesReadTheEnergyTable) {
    render::PathTracingSettings settings;
    render::RaySceneBinding scene;
    CHECK(!render::PathTracingNeedsGlassEnergy(settings, scene));
    scene.subsurfaces = true;
    CHECK(!render::PathTracingNeedsGlassEnergy(settings, scene));
    scene.translucents = true;
    CHECK(render::PathTracingNeedsGlassEnergy(settings, scene));
    scene.translucents = false;
    scene.waters = true;
    CHECK(render::PathTracingNeedsGlassEnergy(settings, scene));
    settings.energyConservation = false;
    CHECK(!render::PathTracingNeedsGlassEnergy(settings, scene));
}

// 하늘의 테이블은 한 변이 cube의 면의 두 배이고 1024칸에서 멈춘다(11.1.1절).
TEST(PathTracing_SkyTableFollowsTheCube) {
    CHECK(render::PathTracingSkyLevels(0) == 0);
    CHECK(render::PathTracingSkyLevels(1) == 1);
    CHECK(render::PathTracingSkyLevels(8) == 4);
    CHECK(render::PathTracingSkyLevels(100) == 8);
    CHECK(render::PathTracingSkyLevels(128) == 8);
    CHECK(render::PathTracingSkyLevels(512) == render::PathTracingMaxSkyLevels);
    CHECK(render::PathTracingSkyLevels(4096) == render::PathTracingMaxSkyLevels);
    CHECK(render::PathTracingSkyNodes(0) == 1);
    CHECK(render::PathTracingSkyNodes(1) == 5);
    CHECK(render::PathTracingSkyNodes(4) == 341);
}

// 화면에서 어림하는 것은 모두 끄고, 무엇을 그릴지와 크기는 그대로 둔다.
TEST(PathTracing_ViewDropsScreenSpaceLighting) {
    render::ViewDesc view;
    view.renderMode = render::RenderMode::PathTracing;
    view.renderPath = render::RenderPath::Deferred;
    view.viewMode = render::RenderViewMode::Wireframe;
    view.renderSize = IntVec2(64, 32);
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
    view.post.reflectionMethod = render::ReflectionMethod::ScreenSpace;
    view.post.ambientOcclusionIntensity = 1.0f;
    view.post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    view.radiaVisualization = render::RadiaVisualization::Scene;
    view.raySceneVisualization = render::RaySceneVisualization::Masks;
    const render::ViewDesc lowered = render::PathTracingViewOf(view);
    CHECK(lowered.renderMode == render::RenderMode::PathTracing);
    CHECK(lowered.renderPath == render::RenderPath::Deferred);
    CHECK(lowered.renderSize.x == 64 && lowered.renderSize.y == 32);
    CHECK(lowered.viewMode == render::RenderViewMode::Lit);
    CHECK(lowered.post.dynamicGlobalIlluminationMethod == render::DynamicGiMethod::None);
    CHECK(lowered.post.reflectionMethod == render::ReflectionMethod::None);
    CHECK(lowered.post.ambientOcclusionIntensity == 0.0f);
    CHECK(lowered.post.antiAliasing == render::AntiAliasingMethod::None);
    CHECK(!lowered.motionBlur && !lowered.subsurfaceEnable);
    CHECK(lowered.radiaVisualization == render::RadiaVisualization::None);
    CHECK(lowered.raySceneVisualization == render::RaySceneVisualization::Masks);
    CHECK(!lowered.post.pathTracing.referenceDepthOfField);
    // 시스템 설정이 있으면 view의 렌즈보다 먼저다.
    render::PathTracingSystemSettings system;
    system.referenceDepthOfField = 1;
    CHECK(render::PathTracingViewOf(view, system).post.pathTracing.referenceDepthOfField);
    view.post.pathTracing.referenceDepthOfField = true;
    CHECK(render::PathTracingViewOf(view).post.pathTracing.referenceDepthOfField);
    system.referenceDepthOfField = 0;
    CHECK(!render::PathTracingViewOf(view, system).post.pathTracing.referenceDepthOfField);
    // 대기도 같다.
    CHECK(!render::PathTracingViewOf(view).post.pathTracing.referenceAtmosphere);
    system.referenceAtmosphere = 1;
    CHECK(render::PathTracingViewOf(view, system).post.pathTracing.referenceAtmosphere);
    view.post.pathTracing.referenceAtmosphere = true;
    CHECK(render::PathTracingViewOf(view).post.pathTracing.referenceAtmosphere);
    system.referenceAtmosphere = 0;
    CHECK(!render::PathTracingViewOf(view, system).post.pathTracing.referenceAtmosphere);
}

TEST(PathTracing_StatsStopAtTheShortSide) {
    CHECK(render::PathTracingStatsMips(IntVec2(1920, 1080)) == render::PathTracingMaxStatsMips);
    CHECK(render::PathTracingStatsMips(IntVec2(16, 400)) == 5);
    CHECK(render::PathTracingStatsMips(IntVec2(400, 15)) == 4);
    CHECK(render::PathTracingStatsMips(IntVec2(3, 3)) == 2);
    CHECK(render::PathTracingStatsMips(IntVec2(1, 64)) == 1);
}

// 씨가 0이면 closure를 고르지 않으므로 0이 나오면 안 된다.
TEST(PathTracing_ClosureSeedsDifferAndAreNeverZero) {
    const uint32 seed = render::PathTracingClosureSeed(3, 2, 64);
    CHECK(seed == render::PathTracingClosureSeed(3, 2, 64));
    CHECK(seed != render::PathTracingClosureSeed(4, 2, 64));
    CHECK(seed != render::PathTracingClosureSeed(3, 1, 64));
    CHECK(seed != render::PathTracingClosureSeed(2, 3, 64));
    CHECK(seed != render::PathTracingClosureSeed(3, 2, 0));
    for (uint32 sample = 0; sample < 256; ++sample) {
        CHECK(render::PathTracingClosureSeed(sample, 0, 0) != 0);
    }
}

// 광선마다의 기록이 버퍼에 담기는 만큼씩 줄을 나눈다.
TEST(PathTracing_BandsFitTheBufferLimit) {
    const IntVec2 size(100, 50);
    // 표면, 그 투과와 세부, 데칼 기록이다.
    constexpr uint64 Row = 100ull * (render::RaySurfaceBytes + render::RaySurfacePathBytes +
                                     render::RayDecalRecordBytes);
    CHECK(render::PathTracingBandRows(size, Row * 50) == 50);
    CHECK(render::PathTracingBandRows(size, Row * 1000) == 50);
    CHECK(render::PathTracingBandRows(size, Row * 50 - 1) == 49);
    CHECK(render::PathTracingBandRows(size, Row) == 1);
    CHECK(render::PathTracingBandRows(size, Row - 1) == 0);
    CHECK(render::PathTracingBandRows(IntVec2(0, 50), Row) == 0);
    // 광선 번호는 32 bit다.
    CHECK(render::PathTracingBandRows(IntVec2(65536, 65536), NumericLimits<uint64>::Max()) ==
          65535);
}

namespace {

render::ViewId ViewOf(uint32 index) noexcept {
    return render::ViewId{SlotHandle{index, 1}};
}

struct HistoryBench {
    HistoryBench() noexcept
        : handles(allocator), retired(allocator), views(allocator), list(allocator) {
    }

    render::RenderHandle Texture(bool ready) noexcept {
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
        if (!handle) {
            return render::RenderHandle{};
        }

        if (ready) {
            // 시험은 상태만 본다. 장치 자원은 없다.
            const graphics::TextureHandle texture{SlotHandle{handle.Value().slot.index, 1}};
            (void)handles.BindTexture(handle.Value(), texture);
        }

        return handle.Value();
    }

    render::RenderHandle Buffer(bool ready) noexcept {
        auto handle = handles.Reserve(render::RenderResourceKind::Buffer);
        if (!handle) {
            return render::RenderHandle{};
        }

        if (ready) {
            const graphics::BufferHandle buffer{SlotHandle{handle.Value().slot.index, 1}};
            (void)handles.BindBuffer(handle.Value(), buffer);
        }

        return handle.Value();
    }

    bool Record(uint32 view, bool colorReady = true, bool backgroundReady = true,
                render::RenderHandle medium = {}, render::RenderHandle skyTable = {},
                render::RenderHandle stats = {}, render::RenderHandle cloudMap = {}) noexcept {
        render::PathTracingHistory history;
        history.view = ViewOf(view);
        history.color = Texture(colorReady);
        history.background = Texture(backgroundReady);
        history.stats = stats;
        history.medium = medium;
        history.skyTable = skyTable;
        history.cloudMap = cloudMap;
        history.accumulation.sampleIndex = view;
        return list.Record(history, retired).IsOk();
    }

    bool AddView(uint32 view, bool reset) noexcept {
        render::RenderViewResult result(allocator);
        result.view.id = ViewOf(view);
        result.historyReset = reset;
        return views.TryPushBack(Move(result)).IsOk();
    }

    bool Begin() noexcept {
        return list.BeginFrame(handles, views.View(), retired).IsOk();
    }

    SystemAllocator allocator;
    render::RenderHandleTable handles;
    Array<render::RenderHandle> retired;
    Array<render::RenderViewResult> views;
    render::PathTracingHistoryList list;
};

} // namespace

// 다시 담지 않아도 프레임을 넘어 남고, 새로 담으면 전의 것만 놓는다.
TEST(PathTracingHistory_StaysUntilReplaced) {
    HistoryBench bench;
    REQUIRE(bench.Record(3) && bench.AddView(3, false));
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(bench.Begin());
        REQUIRE(bench.list.Find(ViewOf(3)) != nullptr && bench.retired.IsEmpty());
    }

    const render::PathTracingHistory before = *bench.list.Find(ViewOf(3));
    CHECK(before.accumulation.sampleIndex == 3);
    REQUIRE(bench.Record(3) && bench.retired.Size() == 2);
    CHECK(bench.retired[0] == before.color && bench.retired[1] == before.background);
    const render::PathTracingHistory* const after = bench.list.Find(ViewOf(3));
    REQUIRE(after != nullptr);
    CHECK(after->color != before.color && after->background != before.background);
}

// 카메라의 매질은 표본을 더하는 동안 같은 handle을 이어 쓴다. 바뀌면 전의 것만 놓고, 준비되지
// 않았으면 이력을 버린다(10.14.4절).
TEST(PathTracingHistory_KeepsTheStartMedium) {
    HistoryBench bench;
    const render::RenderHandle medium = bench.Buffer(true);
    REQUIRE(bench.Record(3, true, true, medium) && bench.Record(3, true, true, medium));
    CHECK(bench.retired.Size() == 2);
    REQUIRE(bench.AddView(3, false) && bench.Begin());
    REQUIRE(bench.list.Find(ViewOf(3)) != nullptr);
    CHECK(bench.list.Find(ViewOf(3))->medium == medium);
    REQUIRE(bench.Record(3) && bench.retired.Size() == 5);
    CHECK(bench.retired[4] == medium);
    REQUIRE(bench.Record(3, true, true, bench.Buffer(false)) && bench.Begin());
    CHECK(bench.list.Find(ViewOf(3)) == nullptr && bench.retired.Size() == 10);
}

// 하늘의 테이블도 같은 규칙이고, 매질과 따로 바뀐다(11.1.1절).
TEST(PathTracingHistory_KeepsTheSkyTable) {
    HistoryBench bench;
    const render::RenderHandle medium = bench.Buffer(true);
    const render::RenderHandle table = bench.Buffer(true);
    REQUIRE(bench.Record(3, true, true, medium, table));
    REQUIRE(bench.Record(3, true, true, medium, table) && bench.retired.Size() == 2);
    REQUIRE(bench.AddView(3, false) && bench.Begin());
    REQUIRE(bench.list.Find(ViewOf(3)) != nullptr);
    CHECK(bench.list.Find(ViewOf(3))->skyTable == table);
    REQUIRE(bench.Record(3, true, true, medium) && bench.retired.Size() == 5);
    CHECK(bench.retired[4] == table);
    REQUIRE(bench.Record(3, true, true, medium, bench.Buffer(false)) && bench.Begin());
    CHECK(bench.list.Find(ViewOf(3)) == nullptr && bench.retired.Size() == 11);
}

// 구름 맵도 표본을 더하는 동안 이어 쓴다(13.9절).
TEST(PathTracingHistory_KeepsTheCloudMap) {
    HistoryBench bench;
    const render::RenderHandle map = bench.Buffer(true);
    REQUIRE(bench.Record(3, true, true, {}, {}, {}, map));
    REQUIRE(bench.Record(3, true, true, {}, {}, {}, map) && bench.retired.Size() == 2);
    REQUIRE(bench.AddView(3, false) && bench.Begin());
    REQUIRE(bench.list.Find(ViewOf(3)) != nullptr);
    CHECK(bench.list.Find(ViewOf(3))->cloudMap == map);
    REQUIRE(bench.Record(3) && bench.retired.Size() == 5);
    CHECK(bench.retired[4] == map);
    REQUIRE(bench.Record(3, true, true, {}, {}, {}, bench.Buffer(false)) && bench.Begin());
    CHECK(bench.list.Find(ViewOf(3)) == nullptr && bench.retired.Size() == 10);
}

// 적응 표본의 통계는 그림과 함께 표본마다 바뀐다(11.4절).
TEST(PathTracingHistory_ReplacesTheStats) {
    HistoryBench bench;
    const render::RenderHandle stats = bench.Texture(true);
    REQUIRE(bench.Record(3, true, true, {}, {}, stats));
    REQUIRE(bench.Record(3, true, true, {}, {}, bench.Texture(true)));
    REQUIRE(bench.retired.Size() == 3);
    CHECK(bench.retired[2] == stats);
    REQUIRE(bench.AddView(3, false) && bench.Begin());
    REQUIRE(bench.list.Find(ViewOf(3)) != nullptr);
    REQUIRE(bench.Record(3, true, true, {}, {}, bench.Texture(false)) && bench.Begin());
    CHECK(bench.list.Find(ViewOf(3)) == nullptr && bench.retired.Size() == 9);
}

// 안내 그림과 잡음을 없앤 그림은 새 표본을 담을 때 함께 놓는다(11.5절).
TEST(PathTracingHistory_ReplacesTheDenoisedImage) {
    HistoryBench bench;
    REQUIRE(bench.Record(3));
    render::PathTracingHistory* const history = bench.list.Find(ViewOf(3));
    REQUIRE(history != nullptr);
    const render::RenderHandle images[] = {bench.Texture(true), bench.Texture(true),
                                           bench.Texture(true)};
    history->albedo = images[0];
    history->normal = images[1];
    history->denoised = images[2];
    REQUIRE(bench.AddView(3, false) && bench.Begin());
    REQUIRE(bench.list.Find(ViewOf(3)) != nullptr && bench.retired.IsEmpty());
    REQUIRE(bench.Record(3) && bench.retired.Size() == 5);
    for (uint32 index = 0; index < 3; ++index) {
        CHECK(bench.retired[2 + index] == images[index]);
    }

    CHECK(bench.list.Find(ViewOf(3))->denoised.IsNull());
}

// 끊긴 view, 사라진 view, 준비되지 않은 텍스처는 버린다. 버린 handle은 모두 놓는다.
TEST(PathTracingHistory_DropsBrokenViews) {
    HistoryBench bench;
    REQUIRE(bench.Record(0) && bench.Record(1) && bench.Record(2, false) &&
            bench.Record(3, true, false) && bench.Record(5));
    REQUIRE(bench.AddView(0, true) && bench.AddView(2, false) && bench.AddView(3, false) &&
            bench.AddView(5, false) && bench.Begin());
    for (uint32 view = 0; view < 5; ++view) {
        CHECK(bench.list.Find(ViewOf(view)) == nullptr);
    }

    CHECK(bench.list.Find(ViewOf(5)) != nullptr && bench.retired.Size() == 8);
    bench.list.Release(bench.retired);
    CHECK(bench.list.Find(ViewOf(5)) == nullptr && bench.retired.Size() == 10);
}

// 표본 번호는 0부터 오르고 목표 표본 수에서 멈추며, 리셋이면 0으로 돌아간다.
TEST(PathTracing_AccumulationAdvancesAndStops) {
    render::PathTracingFrame frame = BaseFrame();
    frame.settings.samplesPerPixel = 3;
    render::PathTracingAccumulation accumulation;
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 0);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 1);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 2);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 3);
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 3);
    CHECK(accumulation.sampleIndex == 3);
    frame.sceneInvalidation = 99;
    CHECK(render::AdvancePathTracingAccumulation(accumulation, frame) == 0);
    CHECK(accumulation.sampleIndex == 1);
}

// 장면 무효화 값은 장면을 바꾸는 packet마다 하나 오르고 빈 packet·로드 대기 수만 있는 packet은
// 그대로다. PathTracing view는 그리지 않고(Views에 없음) Error를 한 번 남기며 Raster view는 그린다.
TEST(PathTracing_RendererInvalidationAndUnsupportedViews) {
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope drained(reset);
    }

    PathTracingErrorCapture capture;
    LogSystem logs(allocator, config);
    REQUIRE(logs.Start() && logs.AddSink(capture));
    LogInstallScope installed(logs);
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    render::ViewDesc views[2];
    for (uint32 index = 0; index < 2; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(32, 32);
        views[index].bufferSize = IntVec2(32, 32);
    }

    views[1].renderMode = render::RenderMode::PathTracing;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{4, 1, 0};
    packet.views = Span<const render::ViewDesc>(views, 2);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 0);
    CHECK(renderer.Views().Size() == 1 && renderer.Views()[0].view.id == views[0].id);
    CHECK(renderer.UnsupportedViewCount() == 1);

    packet.changes.pendingLoads = 3;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 0);
    packet.changes.pendingLoads = 0;
    packet.changes.fogChanged = true;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 1);
    packet.changes.fogChanged = false;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 1);
    CHECK(renderer.UnsupportedViewCount() == 4);
    (void)logs.Pump();
    CHECK(capture.errors == 1);
    // skinned pose 목록도 장면을 바꾼다(38.5b절 RS12b — 없는 인스턴스면 장면이 거부하고 Error).
    const render::RenderSkinBone bone;
    const render::RenderSkinPose poses[] = {{render::RenderInstanceId{SlotHandle{0, 1}},
                                             Span<const render::RenderSkinBone>(&bone, 1),
                                             false,
                                             {}}};
    packet.changes.skinPoses = Span<const render::RenderSkinPose>(poses, 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.PathTracingInvalidation() == 2);
}

// 광선을 쏠 수 있으면 메시를 그리지 않고 광선 추적 장면에 넣는다. 멀리 있는 것도 넣는다. 설정이나
// 장치가 모자라면 까닭이 있다(RayScene 10.1절).
TEST(PathTracing_SupportedViewsTraceInsteadOfDrawing) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial unlit(allocator, {});
    REQUIRE(unlit.ready);
    const renderer_test::BoxMesh mesh(50.0);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, unlit.Desc()}};
    const render::RenderMeshAdd meshAdds[] = {{renderer_test::BoxMeshId(), mesh.desc}};
    const render::RenderInstanceAdd adds[] = {
        renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(300.0)),
        renderer_test::InstanceAddOf(1, renderer_test::TranslationOf(-90000.0))};
    render::ViewDesc view;
    view.id = ViewOf(0);
    view.renderSize = view.bufferSize = IntVec2(32, 32);
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{4, 1, 0};
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds = materialAdds;
    packet.changes.meshAdds = meshAdds;
    packet.changes.adds = adds;
    render::RaySceneCaps caps;
    caps.supported = caps.hitMaterials = caps.pathTracing = true;
    renderer.SetRaySceneCaps(caps);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(!renderer.Views()[0].view.pathTraced && !renderer.Views()[0].baseBatches.IsEmpty());
    CHECK(!renderer.RayScenes().ViewTracesRays(view));

    packet.changes = render::SceneChangeList{};
    view.renderMode = render::RenderMode::PathTracing;
    REQUIRE(renderer.ApplyFrame(packet, 2));
    REQUIRE(renderer.Views().Size() == 1);
    const render::RenderViewResult& traced = renderer.Views()[0];
    CHECK(traced.view.pathTraced && traced.shadesRayHits && traced.historyReset);
    CHECK(traced.batches.IsEmpty() && traced.materialDepthBatches.IsEmpty() &&
          traced.baseBatches.IsEmpty() && traced.velocityBatches.IsEmpty());
    const render::RaySceneInstances* const instances = renderer.RayScenes().FindScene(packet.scene);
    REQUIRE(instances != nullptr);
    CHECK(instances->Candidates().Size() == 2);
    CHECK(renderer.UnsupportedViewCount() == 0);

    REQUIRE(renderer.ApplyFrame(packet, 3));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(!renderer.Views()[0].historyReset);

    caps.hitMaterials = false;
    renderer.SetRaySceneCaps(caps);
    CHECK(renderer.RayScenes().PathTracingBlocker() != nullptr);
    REQUIRE(renderer.ApplyFrame(packet, 4));
    CHECK(renderer.Views().IsEmpty() && renderer.UnsupportedViewCount() == 1);
}

} // namespace path_tracing_tests_file
