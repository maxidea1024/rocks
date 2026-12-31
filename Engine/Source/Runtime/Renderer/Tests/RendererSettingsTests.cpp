#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/ConsoleSettings.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/DeviceTypes.h>
#include <Renderer/DisplayOutput.h>
#include <Platform/Thread.h>
#include <RenderData/TextureStreamingSettings.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 렌더러 설정 시험이다(Docs/Design/Renderer 22.9.2절, 결정 RA4): render.gpu_scene.max_instances의
// 기본값 2,097,152와 장치 typed buffer 원소 수를 항목의 float4 수로 나눈 값과의 작은 값,
// render.depth_prepass(23.5절 개정 33)의 기본 켬과 끔.
using namespace rocks;

namespace renderer_settings_tests_file {

TEST(RendererSettings_GpuSceneCapacityIsTheSmallerLimit) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::GpuSceneMaxInstancesSetting() == render::DefaultGpuSceneMaxInstances);
    // D3D 2^27 원소면 설정이, GLES 최소 보장 65536이면 장치가 작다.
    CHECK(render::GpuSceneCapacityFor(1u << 27) == render::DefaultGpuSceneMaxInstances);
    // 인스턴스 하나가 float4 13개다.
    CHECK(render::GpuSceneCapacityFor(65536) == 65536 / 13);
    CHECK(render::GpuSceneCapacityFor(10) == 0);
}

// 설정 층의 값을 따르고(용량 = 작은 값), 범위 밖 값은 받지 않는다.
TEST(RendererSettings_AssignedGpuSceneLimitIsRead) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.gpu_scene.max_instances", "1000"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::GpuSceneMaxInstancesSetting() == 1000);
    CHECK(render::GpuSceneCapacityFor(1u << 27) == 1000);
    CHECK(render::GpuSceneCapacityFor(65536) == 1000);
    CHECK(render::GpuSceneCapacityFor(1300) == 100);
}

// whole-scene 그림자 캐시(43.5c절 BW3a·43.5d절 BW3b)는 local 켬·150 MiB·CSM 끔이 기본(UE 기본)이고
// render.shadow.csm_caching 1로 CSM 캐시를 켠다.
TEST(RendererSettings_ShadowCacheDefaultsAndCsmCaching) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::ShadowCacheSettings cache = render::ShadowCacheSettingsFromCVars();
        CHECK(cache.cacheWholeScene);
        CHECK(cache.wholeSceneCacheMb == 150);
        CHECK(!cache.csmCaching);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "render.shadow.csm_caching",
                                  "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::ShadowCacheSettingsFromCVars().csmCaching);
}

// 실시간 sky light capture 시간 분할(43.5e절 BW4)은 켬·2면이 기본(UE 기본)이고 범위 안 값을 따른다.
TEST(RendererSettings_SkyLightTimeSliceDefaultsAndAssignment) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::SkyLightTimeSliceSettings slice =
            render::SkyLightTimeSliceSettingsFromCVars();
        CHECK(slice.enabled);
        CHECK(slice.facesPerFrame == render::SkyLightTimeSliceDefaultFacesPerFrame);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.sky_light.real_time_capture.time_slice", "0"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.sky_light.real_time_capture.faces_per_frame", "6"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::SkyLightTimeSliceSettings slice = render::SkyLightTimeSliceSettingsFromCVars();
    CHECK(!slice.enabled);
    CHECK(slice.facesPerFrame == 6);
}

// depth prepass는 기본 켬이고 0을 주면 끈다.
TEST(RendererSettings_DepthPrepassDefaultsOnAndCanBeTurnedOff) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::DepthPrepassSetting());
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "render.depth_prepass", "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(!render::DepthPrepassSetting());
}

// DBuffer decal 허용은 기본 켬이고 0을 주면 끈다(UE r.DBuffer).
TEST(RendererSettings_DBufferDecalsDefaultOnAndCanBeTurnedOff) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::DBufferDecalsSetting());
        CHECK(render::RendererGpuDesc{}.dbufferDecals);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "render.dbuffer", "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(!render::DBufferDecalsSetting());
}

// 다층 표면 저장은 기본 켬이고 0을 주면 GBuffer 저장이다(LayeredSurface 8.6절).
TEST(RendererSettings_LayeredSurfaceStorageDefaultOnAndCanBeTurnedOff) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::LayeredSurfaceStorageSetting());
        CHECK(render::RendererGpuDesc{}.layeredSurfaceStorage);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "render.layered.storage", "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(!render::LayeredSurfaceStorageSetting());
}

// toon profile atlas 폭은 기본 64이고 desc 기본값과 같다(ToonShading 5절).
TEST(RendererSettings_ToonProfileResolutionDefaultAndOverride) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::ToonProfileResolutionSetting() == render::DefaultToonProfileResolution);
        CHECK(render::RendererGpuDesc{}.toonProfileResolution ==
              render::DefaultToonProfileResolution);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.toon.profile_resolution", "256"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::ToonProfileResolutionSetting() == 256);
}

// specular profile atlas 폭은 기본 64이고 desc 기본값과 같다(LayeredSurface 12.3절).
TEST(RendererSettings_SpecularProfileResolutionDefaultAndOverride) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::SpecularProfileResolutionSetting() ==
              render::DefaultSpecularProfileResolution);
        CHECK(render::RendererGpuDesc{}.specularProfileResolution ==
              render::DefaultSpecularProfileResolution);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.material.specular_profile_resolution", "256"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::SpecularProfileResolutionSetting() == 256);
}

// Toon의 확산 합치기와 반사 계단은 기본 끔이다(ToonShading 6.2·6.3절).
TEST(RendererSettings_ToonLightingOptionsDefaultAndOverride) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(!render::ToonUnifiedDiffuseSetting());
        CHECK(!render::ToonReflectionQuantizationSetting());
        CHECK(!render::RendererGpuDesc{}.toonUnifiedDiffuse);
        CHECK(!render::RendererGpuDesc{}.toonReflectionQuantization);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.toon.unified_diffuse", "1"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.toon.reflection_quantization", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::ToonUnifiedDiffuseSetting());
    CHECK(render::ToonReflectionQuantizationSetting());
}

// Subsurface 투과 기준 거리는 기본 0.15 m이고 [0.05, 1] 밖 값은 받지 않는다(32.3절 RS9a1).
TEST(RendererSettings_SubsurfaceTransmittanceDistanceDefaultAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::SubsurfaceTransmittanceDistanceSetting() ==
              render::DefaultSubsurfaceTransmittanceDistance);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.subsurface.transmittance_distance", "0.5"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::SubsurfaceTransmittanceDistanceSetting() == 0.5f);
}

// SubsurfaceProfile 산란은 기본 켬·배율 1이고 둘 다 바꿀 수 있으며 범위 밖 값은 받지
// 않는다(32.6.13절 RS9b2b — UE r.SubsurfaceScattering·r.SSS.Scale).
TEST(RendererSettings_SubsurfaceEnableAndScaleDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::SubsurfaceEnableSetting());
        CHECK(render::SubsurfaceScaleSetting() == render::DefaultSubsurfaceScale);
        CHECK(render::ViewDesc{}.subsurfaceEnable);
        CHECK(render::ViewDesc{}.subsurfaceScale == render::DefaultSubsurfaceScale);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.subsurface.enable", "0"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.subsurface.scale", "0.25"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(!render::SubsurfaceEnableSetting());
        CHECK(render::SubsurfaceScaleSetting() == 0.25f);
    }

    {
        // UE r.SSS.Scale처럼 1보다 큰 배율도 받는다(산란 반경을 키운다).
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.subsurface.scale", "2.5"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::SubsurfaceScaleSetting() == 2.5f);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.subsurface.enable",
                                 "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.subsurface.scale",
                                 "-0.5"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::SubsurfaceEnableSetting());
    CHECK(render::SubsurfaceScaleSetting() == render::DefaultSubsurfaceScale);
}

// 노출 전 배율 고정값은 기본 0(없음)이고 음수는 받지 않는다(51.4.1절 PP1a — UE
// r.EyeAdaptation.PreExposureOverride). ViewDesc 기본은 Fixed 1이다.
TEST(RendererSettings_PreExposureOverrideDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::PreExposureOverrideSetting() == 0.0f);
        CHECK(render::ViewDesc{}.preExposureMode == render::PreExposureMode::Fixed);
        CHECK(render::ViewDesc{}.preExposure == 1.0f);
        CHECK(render::ViewDesc{}.preExposureOverride == 0.0f);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.eye_adaptation.pre_exposure_override", "0.5"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::PreExposureOverrideSetting() == 0.5f);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.eye_adaptation.pre_exposure_override", "-1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::PreExposureOverrideSetting() == 0.0f);
}

// bloom 지역 노출 적용은 기본 1이고 0·1만 받는다(51.4.3절 PP1c2 — UE r.Bloom.ApplyLocalExposure).
TEST(RendererSettings_ApplyLocalExposureToBloomDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::ApplyLocalExposureToBloomSetting());
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.bloom.apply_local_exposure", "0"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(!render::ApplyLocalExposureToBloomSetting());
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.bloom.apply_local_exposure", "2"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::ApplyLocalExposureToBloomSetting());
}

// 처리 해상도·축소 품질 둘은 기본 1/2·bilinear·넷 평균이고 범위 밖을 거부한다(51.4.6절 PP1f3).
TEST(RendererSettings_PostProcessingResolutionDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::PostProcessingResolutionSetting() == render::PostProcessingResolution::Half);
        CHECK(render::PostDownsampleQualitySetting() == render::BloomDownsampleMode::Bilinear);
        CHECK(render::PostDownsampleChainQualitySetting() == render::BloomDownsampleMode::High);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.post_processing.quarter_resolution_downsample", "2"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.post_processing.downsample_quality", "1"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.post_processing.downsample_chain_quality", "0"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::PostProcessingResolutionSetting() ==
              render::PostProcessingResolution::Eighth);
        CHECK(render::PostDownsampleQualitySetting() == render::BloomDownsampleMode::High);
        CHECK(render::PostDownsampleChainQualitySetting() == render::BloomDownsampleMode::Bilinear);
        // 게임 lane이 싣는 설정을 렌더러가 view마다 사슬 입력에 그대로 넘긴다(PP1f3 리뷰 S2-2).
        render::PostChainInputs inputs;
        render::FillPostChainSettings(render::PostChainSettingsFromCVars(), inputs);
        CHECK(inputs.processingResolution == render::PostProcessingResolution::Eighth);
        CHECK(inputs.downsampleQuality == render::BloomDownsampleMode::High);
        CHECK(inputs.downsampleChainQuality == render::BloomDownsampleMode::Bilinear);
        CHECK(inputs.applyLocalExposureToBloom == render::ApplyLocalExposureToBloomSetting());
        CHECK(inputs.exposureFusionTargetLuminance ==
              render::ExposureFusionTargetLuminanceSetting());
        CHECK(inputs.exposureFusionLevels == render::ExposureFusionLevelsSetting());
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.post_processing.quarter_resolution_downsample", "3"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.post_processing.quarter_resolution_downsample", "-1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.post_processing.downsample_quality", "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.post_processing.downsample_chain_quality", "-1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::PostProcessingResolutionSetting() == render::PostProcessingResolution::Half);
}

// 후처리 사슬 설정의 기본값은 CVar 기본값과 같다(41.6c절 개정 606 — 설정을 넘기지 않는 호스트).
TEST(RendererSettings_PostChainSettingsDefaultsMatchCVars) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::PostChainSettings expected;
    const render::PostChainSettings read = render::PostChainSettingsFromCVars();
    CHECK(read.applyLocalExposureToBloom == expected.applyLocalExposureToBloom);
    CHECK(read.processingResolution == expected.processingResolution);
    CHECK(read.downsampleQuality == expected.downsampleQuality);
    CHECK(read.downsampleChainQuality == expected.downsampleChainQuality);
    CHECK(read.exposureFusionTargetLuminance == expected.exposureFusionTargetLuminance);
    CHECK(read.exposureFusionLevels == expected.exposureFusionLevels);
    CHECK(read.localExposureVisualizationMode == expected.localExposureVisualizationMode);
    CHECK(read.eyeAdaptationVisualizeDebugType == expected.eyeAdaptationVisualizeDebugType);
    CHECK(read.visualizeLuminanceScale == expected.visualizeLuminanceScale);
}

// 렌더 lane 자리의 스레드가 채우는 사슬 입력이다.
struct LaneFill {
    render::PostChainSettings given;
    render::PostChainInputs inputs;
};

void FillOnLane(void* raw) noexcept {
    auto& fill = *static_cast<LaneFill*>(raw);
    render::FillPostChainSettings(fill.given, fill.inputs);
}

// 사슬 입력 채우기는 받은 설정 아홉 칸만 쓴다. CVar snapshot이 묶이지 않은 스레드(렌더 lane)에서도
// 부를 수 있다(41.6c절 개정 606).
TEST(RendererSettings_FillPostChainSettingsWorksWithoutASnapshot) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    render::PostChainSettings given;
    given.applyLocalExposureToBloom = false;
    given.processingResolution = render::PostProcessingResolution::Eighth;
    given.downsampleQuality = render::BloomDownsampleMode::High;
    given.downsampleChainQuality = render::BloomDownsampleMode::Bilinear;
    given.exposureFusionTargetLuminance = 0.25f;
    given.exposureFusionLevels = 5;
    given.localExposureVisualizationMode = 3;
    given.eyeAdaptationVisualizeDebugType = 2;
    given.visualizeLuminanceScale = 4.0f;
    LaneFill fill{given, {}};
    platform::Thread lane;
    REQUIRE(lane.Start(&FillOnLane, &fill) == platform::ThreadStatus::Success);
    REQUIRE(lane.Join() == platform::ThreadStatus::Success);
    const render::PostChainInputs& inputs = fill.inputs;
    CHECK(!inputs.applyLocalExposureToBloom);
    CHECK(inputs.processingResolution == render::PostProcessingResolution::Eighth);
    CHECK(inputs.downsampleQuality == render::BloomDownsampleMode::High);
    CHECK(inputs.downsampleChainQuality == render::BloomDownsampleMode::Bilinear);
    CHECK(inputs.exposureFusionTargetLuminance == 0.25f);
    CHECK(inputs.exposureFusionLevels == 5);
    CHECK(inputs.localExposureVisualizationMode == 3);
    CHECK(inputs.eyeAdaptationVisualizeDebugType == 2);
    CHECK(inputs.visualizeLuminanceScale == 4.0f);
}

// exposure fusion 목표 휘도·단 수는 기본 0.5·16이고 int 전체를 받는다(51.4.4절 PP1d — UE는 쓸 때
// 자른다).
TEST(RendererSettings_ExposureFusionDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::ExposureFusionTargetLuminanceSetting() == 0.5f);
        CHECK(render::ExposureFusionLevelsSetting() == 16);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.local_exposure.fusion_target_luminance", "0.4"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.local_exposure.fusion_levels", "-3"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::ExposureFusionTargetLuminanceSetting() == 0.4f);
    CHECK(render::ExposureFusionLevelsSetting() == -3);
}

// 지역 노출 가시화 방식은 기본 0이고 int 전체를 받는다(51.4.5절 PP1e2 — 사슬이 쓸 때 [0, 9]로
// 자른다).
TEST(RendererSettings_LocalExposureVisualizationModeDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::LocalExposureVisualizationModeSetting() == 0);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.local_exposure.visualization_mode", "12"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::LocalExposureVisualizationModeSetting() == 12);
}

// HDR 가시화 debug type은 기본 0이고 int 전체, 휘도 배율은 기본 1이다(51.4.5절 PP1e3).
TEST(RendererSettings_EyeAdaptationVisualizeDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::EyeAdaptationVisualizeDebugTypeSetting() == 0);
        CHECK(render::EyeAdaptationVisualizeLuminanceScaleSetting() == 1.0f);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.eye_adaptation.visualize_debug_type", "7"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.eye_adaptation.visualize_luminance_scale", "2.5"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::EyeAdaptationVisualizeDebugTypeSetting() == 7);
    CHECK(render::EyeAdaptationVisualizeLuminanceScaleSetting() == 2.5f);
}

// view 노출 선택 설정 여섯은 UE 기본값(확장은 Rocks 기존 동작 1)이고 범위를 지킨다(51.4.6절 PP1f1).
TEST(RendererSettings_EyeAdaptationOptionsDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::EyeAdaptationMethodOverrideSetting() == -1);
        CHECK(render::EyeAdaptationQualitySetting() == 2);
        CHECK(render::EyeAdaptationLensAttenuationSetting() == 0.78f);
        CHECK(render::EyeAdaptationBlackHistogramBucketInfluenceSetting() == 0.0);
        CHECK(render::EyeAdaptationExponentialTransitionDistanceSetting() == 1.5);
        CHECK(render::AutoExposureExtendLuminanceRangeSetting());
        // PP1f2: 휘도 가중 방식·커브 LUT 넷.
        CHECK(render::AutoExposureLuminanceMethodSetting() == 0);
        CHECK(render::EyeAdaptationCurveLutSetting());
        CHECK(render::EyeAdaptationCurveLutSamplesSetting() == 64);
        CHECK(render::EyeAdaptationCurveLutMinXSetting() == -10.0);
        CHECK(render::EyeAdaptationCurveLutMaxXSetting() == 20.0);
        // PP1f4: illuminance 노출 여덟은 view 설정으로만 읽는다(UE r.AutoExposure.IgnoreMaterials
        // 기본 — 아래 filled 대조가 ViewDesc 기본과 같음을 본다).
        // 기본 설정의 view 노출 설정은 ViewDesc 기본과 같다.
        render::ViewExposureSettings filled;
        filled.quality = 0;
        render::FillViewExposureSettings(filled);
        const render::ViewExposureSettings defaults;
        CHECK(filled.methodOverride == defaults.methodOverride);
        CHECK(filled.quality == defaults.quality);
        CHECK(filled.lensAttenuation == defaults.lensAttenuation);
        CHECK(filled.blackHistogramBucketInfluence == defaults.blackHistogramBucketInfluence);
        CHECK(filled.exponentialTransitionDistance == defaults.exponentialTransitionDistance);
        CHECK(filled.extendLuminanceRange == defaults.extendLuminanceRange);
        CHECK(filled.luminanceMethod == defaults.luminanceMethod);
        CHECK(filled.curveLut == defaults.curveLut);
        CHECK(filled.curveLutSamples == defaults.curveLutSamples);
        CHECK(filled.curveLutMinX == defaults.curveLutMinX);
        CHECK(filled.curveLutMaxX == defaults.curveLutMaxX);
        CHECK(!filled.ignoreMaterials && filled.ignoreMaterialsReconstruct);
        CHECK(filled.ignoreMaterialsPositionBias == 10.0f);
        CHECK(filled.ignoreMaterialsLuminanceScale == 0.18f);
        CHECK(filled.ignoreMaterialsMinBaseColorLuminance == 0.01f);
        CHECK(filled.ignoreMaterialsPrecalculated && filled.ignoreMaterialsDownscaleFactor == 2);
        CHECK(!filled.ignoreMaterialsDebug);
        CHECK(!defaults.ignoreMaterials && defaults.ignoreMaterialsReconstruct);
        CHECK(filled.ignoreMaterialsPositionBias == defaults.ignoreMaterialsPositionBias);
        CHECK(filled.ignoreMaterialsLuminanceScale == defaults.ignoreMaterialsLuminanceScale);
        CHECK(filled.ignoreMaterialsMinBaseColorLuminance ==
              defaults.ignoreMaterialsMinBaseColorLuminance);
        CHECK(defaults.ignoreMaterialsPrecalculated && !defaults.ignoreMaterialsDebug);
        CHECK(filled.ignoreMaterialsDownscaleFactor == defaults.ignoreMaterialsDownscaleFactor);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.eye_adaptation.method_override", "3"},
            {"render.eye_adaptation_quality", "0"},
            {"render.eye_adaptation.lens_attenuation", "0.65"},
            {"render.eye_adaptation.black_histogram_bucket_influence", "0.5"},
            {"render.eye_adaptation.exponential_transition_distance", "2"},
            {"render.auto_exposure.extend_default_luminance_range", "0"},
            {"render.auto_exposure.luminance_method", "2"},
            {"render.eye_adaptation.exposure_compensation_curve_lut", "0"},
            {"render.eye_adaptation.exposure_compensation_curve_lut.num_samples", "16"},
            {"render.eye_adaptation.exposure_compensation_curve_lut.min_x", "-5"},
            {"render.eye_adaptation.exposure_compensation_curve_lut.max_x", "15"},
            {"render.auto_exposure.ignore_materials", "1"},
            {"render.auto_exposure.ignore_materials.reconstruct_from_scene_color", "0"},
            {"render.auto_exposure.ignore_materials.evaluation_position_bias", "25"},
            {"render.auto_exposure.ignore_materials.luminance_scale", "0.5"},
            {"render.auto_exposure.ignore_materials.min_base_color_luminance", "0.25"},
            {"render.auto_exposure.ignore_materials.use_precalculated_illuminance", "0"},
            {"render.auto_exposure.ignore_materials.downscale_factor", "4"},
            {"render.auto_exposure.ignore_materials.debug", "1"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::EyeAdaptationMethodOverrideSetting() == 3);
        CHECK(render::EyeAdaptationQualitySetting() == 0);
        CHECK(render::EyeAdaptationLensAttenuationSetting() == 0.65f);
        CHECK(render::EyeAdaptationBlackHistogramBucketInfluenceSetting() == 0.5);
        CHECK(render::EyeAdaptationExponentialTransitionDistanceSetting() == 2.0);
        CHECK(!render::AutoExposureExtendLuminanceRangeSetting());
        render::ViewExposureSettings filled;
        render::FillViewExposureSettings(filled);
        CHECK(filled.methodOverride == 3 && filled.quality == 0);
        CHECK(filled.lensAttenuation == 0.65f && filled.blackHistogramBucketInfluence == 0.5f);
        CHECK(filled.exponentialTransitionDistance == 2.0f && !filled.extendLuminanceRange);
        CHECK(filled.luminanceMethod == 2 && !filled.curveLut && filled.curveLutSamples == 16);
        CHECK(filled.curveLutMinX == -5.0f && filled.curveLutMaxX == 15.0f);
        CHECK(filled.ignoreMaterials && !filled.ignoreMaterialsReconstruct);
        CHECK(filled.ignoreMaterialsPositionBias == 25.0f);
        CHECK(filled.ignoreMaterialsLuminanceScale == 0.5f);
        CHECK(filled.ignoreMaterialsMinBaseColorLuminance == 0.25f);
        CHECK(!filled.ignoreMaterialsPrecalculated && filled.ignoreMaterialsDownscaleFactor == 4);
        CHECK(filled.ignoreMaterialsDebug);
    }

    const char* const rejected[][2] = {
        {"render.eye_adaptation.method_override", "-3"},
        {"render.eye_adaptation.method_override", "4"},
        {"render.eye_adaptation_quality", "4"},
        {"render.eye_adaptation_quality", "-1"},
        {"render.eye_adaptation.lens_attenuation", "-0.1"},
        {"render.eye_adaptation.exponential_transition_distance", "0"},
        {"render.auto_exposure.extend_default_luminance_range", "2"},
        {"render.auto_exposure.luminance_method", "3"},
        {"render.eye_adaptation.exposure_compensation_curve_lut.num_samples", "0"},
        {"render.eye_adaptation.exposure_compensation_curve_lut.num_samples", "4097"},
        {"render.auto_exposure.ignore_materials", "2"},
        {"render.auto_exposure.ignore_materials.reconstruct_from_scene_color", "-1"},
        {"render.auto_exposure.ignore_materials.evaluation_position_bias", "-1"},
        {"render.auto_exposure.ignore_materials.luminance_scale", "-0.1"},
        {"render.auto_exposure.ignore_materials.min_base_color_luminance", "-0.1"},
        {"render.auto_exposure.ignore_materials.use_precalculated_illuminance", "2"},
        {"render.auto_exposure.ignore_materials.downscale_factor", "0"},
        {"render.auto_exposure.ignore_materials.downscale_factor", "17"},
        {"render.auto_exposure.ignore_materials.debug", "2"}};
    for (const auto& assignment : rejected) {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// 후처리 머티리얼 설정 셋은 ViewDesc 기본과 같고, 대입은 그 필드만 바꾸며, 0·1만 받는다(51.9.6절
// PP6c).
TEST(RendererSettings_PostMaterialDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewPostMaterialSettings filled;
        filled.enabled = false;
        filled.stencilTest = false;
        filled.blendModes = false;
        render::FillViewPostMaterialSettings(filled);
        CHECK(filled == render::ViewPostMaterialSettings{});
        CHECK(filled.enabled && filled.stencilTest && filled.blendModes);
    }

    const char* const names[] = {"render.post_materials", "render.post_materials.stencil_test",
                                 "render.post_materials.blend_modes"};
    for (uint32 off = 0; off < 3; ++off) {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", names[off], "0"));
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", names[off], "2"));
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", names[off], "-1"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewPostMaterialSettings filled;
        render::FillViewPostMaterialSettings(filled);
        CHECK(filled.enabled == (off != 0));
        CHECK(filled.stencilTest == (off != 1));
        CHECK(filled.blendModes == (off != 2));
    }
}

// custom depth 설정 셋은 ViewDesc 기본과 같고, 범위를 지킨다(51.9.5절 PP6b).
TEST(RendererSettings_CustomDepthDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewCustomDepthSettings filled;
        filled.mode = 3;
        filled.temporalAaJitter = false;
        render::FillViewCustomDepthSettings(filled);
        CHECK(filled == render::ViewCustomDepthSettings{});
        CHECK(filled.mode == 1 && filled.order == 2 && filled.temporalAaJitter);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {{"render.custom_depth", "3"},
                                              {"render.custom_depth.order", "0"},
                                              {"render.custom_depth.temporal_aa_jitter", "0"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewCustomDepthSettings filled;
        render::FillViewCustomDepthSettings(filled);
        CHECK(filled.mode == 3 && filled.order == 0 && !filled.temporalAaJitter);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const rejected[][2] = {{"render.custom_depth", "4"},
                                       {"render.custom_depth", "-1"},
                                       {"render.custom_depth.order", "3"},
                                       {"render.custom_depth.temporal_aa_jitter", "2"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// 반사 섞기 설정 다섯은 ViewDesc 기본과 같고, 범위를 지킨다(30.6.8절 RS7e3).
TEST(RendererSettings_ReflectionMixingDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewReflectionMixingSettings filled;
        filled.enabled = false;
        filled.largestWeight = 1.0f;
        render::FillViewReflectionMixingSettings(filled);
        CHECK(filled == render::ViewReflectionMixingSettings{});
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.reflection_capture.lightmap_mixing", "0"},
            {"render.reflection_capture.lightmap_mix_based_on_roughness", "0"},
            {"render.reflection_capture.lightmap_begin_mixing_roughness", "0.25"},
            {"render.reflection_capture.lightmap_end_mixing_roughness", "0.5"},
            {"render.reflection_capture.lightmap_mix_largest_weight", "2"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewReflectionMixingSettings filled;
        render::FillViewReflectionMixingSettings(filled);
        CHECK((!filled.enabled && !filled.basedOnRoughness));
        CHECK((filled.beginRoughness == 0.25f && filled.endRoughness == 0.5f));
        CHECK(filled.largestWeight == 2.0f);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const rejected[][2] = {
        {"render.reflection_capture.lightmap_mixing", "2"},
        {"render.reflection_capture.lightmap_begin_mixing_roughness", "-0.5"},
        {"render.reflection_capture.lightmap_end_mixing_roughness", "1.5"},
        {"render.reflection_capture.lightmap_mix_largest_weight", "-1"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// motion blur 설정 열하나는 ViewDesc 기본과 같고, 대입은 그 필드만 바꾸며, 범위를 지킨다(51.6.2절
// PP3).
TEST(RendererSettings_MotionBlurDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewMotionBlurSettings filled;
        filled.quality = 0;
        filled.visualizeDebugInformation = false;
        render::FillViewMotionBlurSettings(filled);
        CHECK(filled == render::ViewMotionBlurSettings{});
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.motion_blur.quality", "2"},
            {"render.motion_blur.scale", "0.5"},
            {"render.motion_blur.amount", "0.25"},
            {"render.motion_blur.max", "10"},
            {"render.motion_blur.target_fps", "0"},
            {"render.motion_blur.directions", "2"},
            {"render.motion_blur.separable", "1"},
            {"render.motion_blur.scatter", "1"},
            {"render.motion_blur.half_res_gather", "0"},
            {"render.motion_blur.visualize", "2"},
            {"render.motion_blur.visualize_debug_information", "0"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewMotionBlurSettings expected;
        expected.quality = 2;
        expected.scale = 0.5f;
        expected.amount = 0.25f;
        expected.max = 10.0f;
        expected.targetFps = 0;
        expected.directions = 2;
        expected.separable = true;
        expected.scatter = true;
        expected.halfResGather = false;
        expected.visualizeMode = 2;
        expected.visualizeDebugInformation = false;
        render::ViewMotionBlurSettings filled;
        render::FillViewMotionBlurSettings(filled);
        CHECK(filled == expected);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const rejected[][2] = {
        {"render.motion_blur.quality", "5"},      {"render.motion_blur.scale", "51"},
        {"render.motion_blur.amount", "1.5"},     {"render.motion_blur.max", "101"},
        {"render.motion_blur.target_fps", "121"}, {"render.motion_blur.directions", "0"},
        {"render.motion_blur.directions", "3"},   {"render.motion_blur.visualize", "3"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// convolution bloom 설정은 ViewDesc 기본과 같고 대입이 필드를 바꾼다(51.8.11절 PP5c).
TEST(RendererSettings_BloomDefaultsAndRange) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    render::ViewBloomSettings filled;
    filled.screenPercentage = 20.0f;
    filled.cacheKernel = false;
    render::FillViewBloomSettings(filled);
    CHECK(filled.screenPercentage == 100.0f && filled.cacheKernel);
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.bloom.screen_percentage", "50"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "render.bloom.cache_kernel",
                                  "0"));
    REQUIRE(context.Sync());
    render::FillViewBloomSettings(filled);
    CHECK(filled.screenPercentage == 50.0f && !filled.cacheKernel);
}

// 톤 매핑 LUT 설정은 ViewDesc 기본과 같고, 대입은 그 필드만 바꾸며, 범위를 지킨다(51.8.2절 PP5a).
TEST(RendererSettings_ColorDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewColorSettings filled;
        filled.grading = false;
        filled.lutSize = 16;
        render::FillViewColorSettings(filled);
        CHECK(filled == render::ViewColorSettings{});
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {{"render.color.grading", "0"},
                                              {"render.color.min", "-0.5"},
                                              {"render.color.mid", "0.25"},
                                              {"render.color.max", "2"},
                                              {"render.lut.size", "48"},
                                              {"render.lut.inner_size", "96"},
                                              {"render.lut.shaper", "1"},
                                              {"render.lut.tonemapping_method", "1"},
                                              {"render.lut.sdr_inverse_eotf", "0"},
                                              {"render.hdr.aces.version", "1"},
                                              {"render.hdr.aces.scene_color_multiplier", "2.5"},
                                              {"render.hdr.aces.gamut_compression", "0.75"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewColorSettings expected;
        expected.grading = false;
        expected.colorMin = -0.5f;
        expected.colorMid = 0.25f;
        expected.colorMax = 2.0f;
        expected.lutSize = 48;
        expected.innerLutSize = 96;
        expected.lutShaper = 1;
        expected.tonemappingMethod = 1;
        expected.sdrInverseEotf = 0;
        expected.acesVersion = 1;
        expected.acesSceneColorMultiplier = 2.5f;
        expected.acesGamutCompression = 0.75f;
        render::ViewColorSettings filled;
        render::FillViewColorSettings(filled);
        CHECK(filled == expected);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const rejected[][2] = {{"render.color.grading", "2"},
                                       {"render.color.max", "11"},
                                       {"render.lut.size", "65"},
                                       {"render.lut.inner_size", "8"},
                                       {"render.lut.shaper", "2"},
                                       {"render.lut.tonemapping_method", "2"},
                                       {"render.lut.sdr_inverse_eotf", "-2"},
                                       {"render.hdr.aces.version", "0"},
                                       {"render.hdr.aces.scene_color_multiplier", "0"},
                                       {"render.hdr.aces.gamut_compression", "1.5"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// 표시 출력 설정은 화면 정보와 합쳐 ViewDesc::displayOutput이 된다(51.8.15절 PP5d1).
TEST(RendererSettings_DisplayOutputSelection) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const auto assign = [&context](const char* name, const char* value) noexcept {
        return context.AddAssignment(config::ConfigLayer::Session, "test", name, value).IsOk() &&
               context.Sync().IsOk();
    };
    render::ViewDisplayOutput filled;
    filled.displayGamma = 1.0f;
    render::FillViewDisplayOutput(filled, nullptr);
    CHECK(math::Abs(filled.minNits - render::ViewDisplayOutput{}.minNits) < 1.0e-9f);
    filled.minNits = render::ViewDisplayOutput{}.minNits;
    CHECK(filled == render::ViewDisplayOutput{});
    CHECK(!render::HdrOutputSetting());

    // HDR 화면이어도 설정을 켜야 쓴다.
    graphics::SwapChainDisplay display;
    display.hdr = true;
    display.maxNits = 600.0f;
    display.red[0] = 0.7f;
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.encoding == render::DisplayEncoding::Srgb);
    REQUIRE(assign("render.hdr.enable", "1"));
    CHECK(render::HdrOutputSetting());
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.encoding == render::DisplayEncoding::Hdr);
    CHECK(filled.peakNits == 600.0f);
    CHECK(filled.limiting.red[0] == static_cast<double>(display.red[0]));
    render::FillViewDisplayOutput(filled, nullptr);
    CHECK(filled.encoding == render::DisplayEncoding::Srgb);
    display.hdr = false;
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.encoding == render::DisplayEncoding::Srgb);

    // 화면이 알린 휘도가 먼저고, override를 켜면 설정이 먼저다.
    display.hdr = true;
    REQUIRE(assign("render.hdr.max_nits", "2000"));
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.peakNits == 600.0f);
    REQUIRE(assign("render.hdr.override_max_nits", "1"));
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.peakNits == 2000.0f);
    REQUIRE(assign("render.hdr.override_max_nits", "0"));
    display.maxNits = 0.0f;
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.peakNits == 2000.0f);

    // 자동 선택보다 고른 값이 먼저다.
    REQUIRE(assign("render.display.encoding", "5"));
    REQUIRE(assign("render.display.gamut", "1"));
    REQUIRE(assign("render.display.gamma", "2.5"));
    REQUIRE(assign("render.hdr.paper_white", "300"));
    REQUIRE(assign("render.hdr.middle_nits", "20"));
    REQUIRE(assign("render.hdr.min_nits_log10", "-2"));
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.encoding == render::DisplayEncoding::LinearWithToneCurve);
    CHECK(filled.gamut == render::ColorGamut::DisplayP3);
    CHECK(filled.displayGamma == 2.5f);
    CHECK(filled.paperWhiteNits == 300.0f);
    CHECK(filled.middleNits == 20.0f);
    CHECK(math::Abs(filled.minNits - 0.01f) < 1.0e-6f);
    REQUIRE(assign("render.display.encoding", "-1"));
    REQUIRE(assign("render.hdr.enable", "0"));
    REQUIRE(assign("render.display.tonemapper_gamma", "1.8"));
    render::FillViewDisplayOutput(filled, &display);
    CHECK(filled.encoding == render::DisplayEncoding::Gamma);
    CHECK(filled.encodingGamma == 1.8f);
    CHECK(render::ValidateDisplayOutput(filled) == nullptr);
    const char* const rejected[][2] = {{"render.hdr.enable", "2"},
                                       {"render.display.encoding", "6"},
                                       {"render.display.gamut", "3"},
                                       {"render.display.gamma", "0.25"},
                                       {"render.display.tonemapper_gamma", "5.5"},
                                       {"render.hdr.min_nits_log10", "1"},
                                       {"render.hdr.middle_nits", "1"},
                                       {"render.hdr.max_nits", "10001"},
                                       {"render.hdr.paper_white", "79"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// 렌즈·필름 설정 열은 ViewDesc 기본과 같고, 대입은 그 필드만 바꾸며, 범위를 지킨다(51.7.2절 PP4).
TEST(RendererSettings_LensDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewLensSettings filled;
        filled.fringeQuality = 0;
        filled.paniniDistance = 1.0f;
        render::FillViewLensSettings(filled);
        CHECK(filled == render::ViewLensSettings{});
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.scene_color_fringe.quality", "0"},
            {"render.scene_color_fringe.max", "3"},
            {"render.film_grain.enable", "0"},
            {"render.film_grain.sequence_length", "8"},
            {"render.lens_flare.quality", "3"},
            {"render.lens_distortion.lut_screen_percentage", "12.5"},
            {"render.lens_distortion.affect_screen_percentage", "0.5"},
            {"render.lens_distortion.panini_d", "1"},
            {"render.lens_distortion.panini_s", "-0.25"},
            {"render.lens_distortion.panini_screen_fit", "0.75"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewLensSettings expected;
        expected.fringeQuality = 0;
        expected.fringeMax = 3.0f;
        expected.filmGrain = false;
        expected.filmGrainSequenceLength = 8;
        expected.lensFlareQuality = 3;
        expected.distortionLutPercentage = 12.5f;
        expected.distortionAffectsScreenPercentage = 0.5f;
        expected.paniniDistance = 1.0f;
        expected.paniniVerticalCompression = -0.25f;
        expected.paniniScreenFit = 0.75f;
        render::ViewLensSettings filled;
        render::FillViewLensSettings(filled);
        CHECK(filled == expected);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const rejected[][2] = {{"render.scene_color_fringe.quality", "2"},
                                       {"render.scene_color_fringe.max", "101"},
                                       {"render.film_grain.sequence_length", "0"},
                                       {"render.lens_flare.quality", "4"},
                                       {"render.lens_distortion.lut_screen_percentage", "0.1"},
                                       {"render.lens_distortion.affect_screen_percentage", "2"},
                                       {"render.lens_distortion.panini_d", "-1"},
                                       {"render.lens_distortion.panini_s", "11"},
                                       {"render.lens_distortion.panini_screen_fit", "-0.5"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// DOF 설정 스물다섯은 ViewDesc 기본과 같고, 대입은 그 필드만 바꾸며, 범위를 지킨다(51.5.2절 PP2).
TEST(RendererSettings_DepthOfFieldDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewDepthOfFieldSettings filled;
        filled.quality = 0;
        filled.maxBackgroundRadius = 1.0f;
        render::FillViewDepthOfFieldSettings(filled);
        CHECK(filled == render::ViewDepthOfFieldSettings{});
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.depth_of_field.quality", "4"},
            {"render.depth_of_field.depth_blur.amount", "-2"},
            {"render.depth_of_field.depth_blur.scale", "0.5"},
            {"render.depth_of_field.depth_blur.resolution_scale", "2"},
            {"render.depth_of_field.gather.resolution_divisor", "1"},
            {"render.depth_of_field.gather.accumulator_quality", "2"},
            {"render.depth_of_field.gather.distinction_limit", "3"},
            {"render.depth_of_field.gather.bokeh", "0"},
            {"render.depth_of_field.gather.postfilter_method", "2"},
            {"render.depth_of_field.gather.ring_count", "3"},
            {"render.depth_of_field.gather.max_mip_count", "2"},
            {"render.depth_of_field.scatter.foreground_compositing", "0"},
            {"render.depth_of_field.scatter.background_compositing", "1"},
            {"render.depth_of_field.scatter.bokeh", "0"},
            {"render.depth_of_field.scatter.min_coc_radius", "4"},
            {"render.depth_of_field.scatter.max_sprite_ratio", "0.25"},
            {"render.depth_of_field.scatter.neighbor_compare_max_color", "20"},
            {"render.depth_of_field.recombine.bokeh", "0"},
            {"render.depth_of_field.recombine.quality", "1"},
            {"render.depth_of_field.recombine.min_fullres_blur_radius", "0.5"},
            {"render.depth_of_field.temporal_aa.quality", "0"},
            {"render.depth_of_field.temporal_aa.coc_bilateral_filter_strength", "0.75"},
            {"render.depth_of_field.temporal_aa.slight_out_of_focus_history_rejection_boost", "1"},
            {"render.depth_of_field.kernel.max_foreground_radius", "0.125"},
            {"render.depth_of_field.kernel.max_background_radius", "0.0625"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::ViewDepthOfFieldSettings expected;
        expected.quality = 4;
        expected.depthBlurAmount = -2.0f;
        expected.depthBlurScale = 0.5f;
        expected.depthBlurResolutionScale = 2.0f;
        expected.gatherResolutionDivisor = 1;
        expected.gatherAccumulatorQuality = 2;
        expected.gatherDistinctionLimit = 3.0f;
        expected.gatherBokeh = false;
        expected.gatherPostfilterMethod = 2;
        expected.gatherRingCount = 3;
        expected.gatherMaxMipCount = 2;
        expected.scatterForegroundCompositing = 0;
        expected.scatterBackgroundCompositing = 1;
        expected.scatterBokeh = false;
        expected.scatterMinCocRadius = 4.0f;
        expected.scatterMaxSpriteRatio = 0.25f;
        expected.scatterNeighborCompareMaxColor = 20.0f;
        expected.recombineBokeh = false;
        expected.recombineQuality = 1;
        expected.recombineMinFullresBlurRadius = 0.5f;
        expected.temporalAAQuality = 0;
        expected.temporalAACocBilateralFilterStrength = 0.75f;
        expected.slightOutOfFocusHistoryRejectionBoost = 1.0f;
        expected.maxForegroundRadius = 0.125f;
        expected.maxBackgroundRadius = 0.0625f;
        render::ViewDepthOfFieldSettings filled;
        render::FillViewDepthOfFieldSettings(filled);
        CHECK(filled == expected);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const rejected[][2] = {
        {"render.depth_of_field.quality", "5"},
        {"render.depth_of_field.gather.resolution_divisor", "0"},
        {"render.depth_of_field.gather.resolution_divisor", "3"},
        {"render.depth_of_field.gather.accumulator_quality", "3"},
        {"render.depth_of_field.gather.postfilter_method", "3"},
        {"render.depth_of_field.gather.ring_count", "2"},
        {"render.depth_of_field.gather.ring_count", "6"},
        {"render.depth_of_field.gather.max_mip_count", "5"},
        {"render.depth_of_field.scatter.foreground_compositing", "2"},
        {"render.depth_of_field.scatter.background_compositing", "3"},
        {"render.depth_of_field.scatter.min_coc_radius", "2.5"},
        {"render.depth_of_field.scatter.max_sprite_ratio", "1.5"},
        {"render.depth_of_field.recombine.quality", "3"},
        {"render.depth_of_field.temporal_aa.quality", "2"},
        {"render.depth_of_field.temporal_aa.coc_bilateral_filter_strength", "-0.5"},
        {"render.depth_of_field.kernel.max_foreground_radius", "1.5"},
        {"render.depth_of_field.kernel.max_background_radius", "-0.1"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// MSAA 표본 수는 기본 1이고 1·2·4만 받는다(31.2절 결정 RS8-1 — 범위 밖과 3은 거부).
TEST(RendererSettings_MsaaCountDefaultsToOneAndAcceptsOneTwoFour) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::MsaaCountSetting() == 1);
        CHECK(render::RendererGpuDesc{}.msaaSampleCount == 1);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(
            context.AddAssignment(config::ConfigLayer::Session, "test", "render.msaa_count", "4"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::MsaaCountSetting() == 4);
    }

    const char* const rejected[] = {"3", "0", "8"};
    for (const char* value : rejected) {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.msaa_count",
                                     value));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::MsaaCountSetting() == 1);
    }
}

// 분리 반투명 설정은 등록되어 기본 끔이고(UE 기본 0과 같다 — 28.4.1절 개정 226) 0·1만 받는다.
TEST(RendererSettings_TranslucencyStandardSeparatedRegisteredAndDefaultsOff) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(!render::TranslucencyStandardSeparatedSetting());
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.translucency.standard_separated", "1"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::TranslucencyStandardSeparatedSetting());
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency.standard_separated", "2"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(!render::TranslucencyStandardSeparatedSetting());
}

// 시험: render.translucency.separate(28.4.2절 RS5c3)는 등록되고 기본 1(UE
// r.SeparateTranslucency)이며 0으로 끄고 범위 밖 값은 거부한다.
TEST(RendererSettings_TranslucencySeparateRegisteredAndDefaultsOn) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::TranslucencySeparateSetting());
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.translucency.separate", "0"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(!render::TranslucencySeparateSetting());
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency.separate", "2"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::TranslucencySeparateSetting());
}

// render.translucency.auto_before_depth_of_field(51.5.9절 PP2d — UE r.Translucency.AutoBeforeDOF)는
// 기본 0.5이고 view 기본값과 같으며, 음수(끔)도 받는다.
TEST(RendererSettings_TranslucencyAutoBeforeDepthOfField) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::TranslucencyAutoBeforeDepthOfFieldSetting() == 0.5f);
        CHECK(render::ViewDesc{}.translucencyAutoBeforeDepthOfField == 0.5f);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.translucency.auto_before_depth_of_field", "-1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::TranslucencyAutoBeforeDepthOfFieldSetting() == -1.0f);
}

// 출력 알파 전파(46.4절 HO1 — UE r.PostProcessing.PropagateAlpha)는 기본 끔이고 1로 켜며, 범위 밖
// 값은 받지 않는다.
TEST(RendererSettings_PropagateAlphaRegisteredAndDefaultsOff) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(!render::PropagateAlphaSetting());
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.post_processing.propagate_alpha", "1"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::PropagateAlphaSetting());
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.post_processing.propagate_alpha", "2"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(!render::PropagateAlphaSetting());
}

// 양자화 dither의 비트 수는 기본 0(표시 형식)이고 0–16을 받는다.
TEST(RendererSettings_QuantizationDitherBits) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    constexpr const char* Name = "render.post_processing.quantization_dither_bits";
    CHECK(render::QuantizationDitherBitsSetting() == 0);
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", Name, "-1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", Name, "17"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", Name, "16"));
    REQUIRE(context.Sync());
    CHECK(render::QuantizationDitherBitsSetting() == 16);
}

// dither의 폭은 1/(2^비트 수 − 1)이다. 0이면 8 bit 화면의 1/255이고, 끄면 0이다.
TEST(PostChain_QuantizationDitherWidth) {
    render::PostSettings settings;
    CHECK(render::PostQuantizationDitherWidth(settings) == 1.0f / 255.0f);
    settings.quantizationDitherBits = 10;
    CHECK(render::PostQuantizationDitherWidth(settings) == 1.0f / 1023.0f);
    settings.quantizationDitherBits = 16;
    CHECK(render::PostQuantizationDitherWidth(settings) == 1.0f / 65535.0f);
    settings.quantizationDitherBits = 40;
    CHECK(render::PostQuantizationDitherWidth(settings) == 1.0f / 65535.0f);
    settings.quantizationDitherBits = -1;
    CHECK(render::PostQuantizationDitherWidth(settings) == 1.0f / 255.0f);
    settings.quantizationDither = false;
    CHECK(render::PostQuantizationDitherWidth(settings) == 0.0f);
}

// primitive alpha holdout 지원(46.5절 HO2 — UE r.Deferred.SupportPrimitiveAlphaHoldout)은 기본 끔인
// boot 값이고 1로 켠다. RendererDesc 기본도 끔이다.
TEST(RendererSettings_SupportPrimitiveAlphaHoldoutDefaultsOffAndCanBeTurnedOn) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(!render::SupportPrimitiveAlphaHoldoutSetting());
        CHECK(!render::RendererDesc{}.supportPrimitiveAlphaHoldout);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.deferred.support_primitive_alpha_holdout", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(render::SupportPrimitiveAlphaHoldoutSetting());
}

// sparse volume texture 설정(48.8절 4·48.9절 9)은 등록되어 UE 기본값이고, 준 값을 읽으며 범위 밖
// 값은 받지 않는다.
TEST(RendererSettings_SparseVolumeTextureStreamingDefaultsAndAssignment) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::SparseVolumeTextureSetting());
        const render::SparseVolumeTextureStreamingSettings streaming =
            render::SparseVolumeTextureStreamingSetting();
        CHECK(!streaming.forceBlockingRequests);
        CHECK(!streaming.emptyPhysicalTileTextures);
        CHECK(streaming.maxPendingRequests == 8192);
        CHECK(streaming.requestSizeKiB == -1);
        CHECK(streaming.bandwidthLimitMiB == 512);
        CHECK(streaming.instanceCleanupThreshold == 5);
        CHECK(streaming.instanceWindowSize == 5.0f);
        CHECK(!streaming.forceEstimateFrameRate);
        CHECK(streaming.requestSizeGranularity == 131072);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.sparse_volume_texture", "0"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.sparse_volume_texture.streaming.max_pending_requests",
                                  "16"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.sparse_volume_texture.streaming.bandwidth_limit", "0"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.sparse_volume_texture.streaming.empty_physical_tile_"
                                  "textures",
                                  "1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.sparse_volume_texture.streaming.request_size_granularity",
                                 "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(!render::SparseVolumeTextureSetting());
    const render::SparseVolumeTextureStreamingSettings streaming =
        render::SparseVolumeTextureStreamingSetting();
    CHECK(streaming.maxPendingRequests == 16);
    CHECK(streaming.bandwidthLimitMiB == 0);
    CHECK(streaming.emptyPhysicalTileTextures);
    CHECK(streaming.requestSizeGranularity == 131072);
}

// 텍스처 품질 묶음(33.2절): 등급 0–4가 render.max_anisotropy를 1·2·4·8·8로 펼치고, 기본 등급 3의
// 시작 값은 8이다(UE TextureQuality). 직접 준 값이 묶음보다 강하고, 범위 밖 값은 받지 않는다.
TEST(RendererSettings_TextureQualityGroupSetsMaxAnisotropy) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::MaxAnisotropySetting() == 8);
    }

    const uint32 expected[render::TextureQualityLevels] = {1, 2, 4, 8, 8};
    for (int32 level = 0; level < render::TextureQualityLevels; ++level) {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        char value[8];
        snprintf(value, sizeof(value), "%d", static_cast<int>(level));
        REQUIRE(
            context.AddAssignment(config::ConfigLayer::Session, "test", "quality.texture", value));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::MaxAnisotropySetting() == expected[level]);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(
            context.AddAssignment(config::ConfigLayer::Session, "test", "quality.texture", "0"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "render.max_anisotropy",
                                      "16"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::MaxAnisotropySetting() == 16);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.max_anisotropy",
                                 "17"));
    CHECK(
        !context.AddAssignment(config::ConfigLayer::Session, "test", "render.max_anisotropy", "0"));
}

// 텍스처 스트리밍 설정(TextureStreaming 5.7.5절): 등록한 기본값은 구조체의 기본값과
// 같고, 준 값이 그대로 나온다. 범위 밖 값은 받지 않는다.
TEST(RendererSettings_TextureStreamingValues) {
    constexpr render::TextureStreamingSettings defaults;
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::TextureStreamingSettings expected = defaults;
        expected.retryRequests = render::TextureStreamingSettingsFromCVars().retryRequests;
        CHECK(render::TextureStreamingSettingsFromCVars() == expected);
    }

    struct Assignment {
        const char* name;
        const char* value;
        // 하나씩은 범위 밖이다. null이면 범위가 없다.
        const char* tooSmall;
        const char* tooLarge;
    };
    const Assignment assignments[] = {
        {"render.texture_streaming.enable", "false", nullptr, nullptr},
        {"render.texture_streaming.pool_size_mb", "700", "-1", "1048577"},
        {"render.texture_streaming.vram_percent", "55", "-1", "101"},
        {"render.texture_streaming.vram_reserve_mb", "512", "-1", "1048577"},
        {"render.texture_streaming.limit_to_vram", "true", nullptr, nullptr},
        {"render.texture_streaming.temporary_mb", "60", "0", "1048577"},
        {"render.texture_streaming.max_uploads_per_frame", "3", "-1", "1048577"},
        {"render.texture_streaming.upload_mb_per_frame", "16", "-1", "1048577"},
        {"render.texture_streaming.frames_per_update", "7", "0", "1001"},
        {"render.texture_streaming.mip_bias", "2", "-1", "17"},
        {"render.texture_streaming.boost", "1.5", "0", "101"},
        {"render.texture_streaming.hidden_scale", "0.25", "0", "1.5"},
        {"render.texture_streaming.max_hidden_boost", "2", "0.5", "101"},
        {"render.texture_streaming.max_screen_size", "1920", "-1", "100001"},
        {"render.texture_group.quality_level", "2", "-2", "4"},
        {"render.texture_group.max_quality_level", "1", "-2", "4"},
        {"render.texture_group.memory_tier", "2", "-1", "3"},
    };
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    for (const Assignment& each : assignments) {
        CHECK(context.AddAssignment(config::ConfigLayer::Session, "test", each.name, each.value));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    // 명령을 부른 횟수는 시험 프로그램 안에서 이어지므로 지금 값과 견준다.
    const uint32 retryRequests = render::TextureStreamingSettingsFromCVars().retryRequests;
    const render::TextureStreamingSettings expected{.enabled = false,
                                                    .poolMebibytes = 700,
                                                    .vramPercent = 55,
                                                    .vramReserveMebibytes = 512,
                                                    .limitToVram = true,
                                                    .temporaryMebibytes = 60,
                                                    .maxUploadsPerFrame = 3,
                                                    .uploadMebibytesPerFrame = 16,
                                                    .framesPerUpdate = 7,
                                                    .mipBias = 2,
                                                    .groupQualityLevel = 2,
                                                    .groupMaxQualityLevel = 1,
                                                    .groupMemoryTier = 2,
                                                    .boost = 1.5f,
                                                    .hiddenScale = 0.25f,
                                                    .maxHiddenBoost = 2.0f,
                                                    .maxScreenSize = 1920.0f,
                                                    .retryRequests = retryRequests};
    CHECK(render::TextureStreamingSettingsFromCVars() == expected);

    for (const Assignment& each : assignments) {
        for (const char* value : {each.tooSmall, each.tooLarge}) {
            CHECK(value == nullptr ||
                  !context.AddAssignment(config::ConfigLayer::Session, "test", each.name, value));
        }
    }
}

namespace {

struct Transcript final : config::ConsoleSink {
    Result<void> Write(StringView value) noexcept override {
        bytes += value.ByteCount();
        return Result<void>::Success();
    }

    usize bytes = 0;
};

} // namespace

// 콘솔 명령 retry_failed는 부를 때마다 횟수를 하나 올린다. 텍스처 캐시가 이것으로 안다.
TEST(RendererSettings_RetryFailedTexturesCommand) {
    SystemAllocator allocator;
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const uint32 before = render::TextureStreamingSettingsFromCVars().retryRequests;
    for (uint32 call = 1; call <= 2; ++call) {
        auto output = SharedPtr<Transcript>::TryMake(allocator);
        REQUIRE(output);
        REQUIRE(
            context.ExecuteConsoleLine("render.texture_streaming.retry_failed", output.Value()));
        // 명령은 다음 Sync에서 실행된다.
        REQUIRE(context.Sync());
        CHECK(output.Value()->bytes != 0);
        CHECK(render::TextureStreamingSettingsFromCVars().retryRequests == before + call);
    }
}

// 텍스처 품질 묶음은 등급마다 스트리밍의 풀과 배율, 풀을 장치 메모리로 줄일지도 정한다(UE
// TextureQuality의 PoolSize·Boost·LimitPoolSizeToVRAM).
// 나머지 스트리밍 설정은 건드리지 않는다.
TEST(RendererSettings_TextureQualityGroupSetsStreamingPool) {
    const uint32 pools[render::TextureQualityLevels] = {400, 600, 800, 1000, 3000};
    for (int32 level = 0; level < render::TextureQualityLevels; ++level) {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        char value[8];
        snprintf(value, sizeof(value), "%d", static_cast<int>(level));
        REQUIRE(
            context.AddAssignment(config::ConfigLayer::Session, "test", "quality.texture", value));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::TextureStreamingSettings expected;
        expected.poolMebibytes = pools[level];
        expected.boost = level == 0 ? 0.3f : 1.0f;
        expected.limitToVram = level < 3;
        expected.maxUploadsPerFrame = level == 0 ? 1 : 0;
        expected.retryRequests = render::TextureStreamingSettingsFromCVars().retryRequests;
        CHECK(render::TextureStreamingSettingsFromCVars() == expected);
    }
}

// 머티리얼 공유 샘플러(33.2절): World 그룹 필터 AnisotropicPoint, 장치 기본 이방성(0), 주소는 준
// 값이다. 이 desc는 장치 검사를 지난다.
TEST(RendererSettings_MaterialSharedSamplerUsesWorldGroupFilter) {
    for (const graphics::AddressMode address :
         {graphics::AddressMode::Wrap, graphics::AddressMode::Clamp}) {
        const graphics::SamplerDesc desc = render::MaterialSharedSamplerDesc(address);
        CHECK(desc.filter == graphics::Filter::AnisotropicPoint);
        CHECK(desc.maxAnisotropy == 0);
        CHECK(graphics::UsesDefaultMaxAnisotropy(desc));
        CHECK(desc.addressU == address && desc.addressV == address && desc.addressW == address);
        CHECK(!desc.comparison);
        CHECK(graphics::IsValidSamplerDesc(desc));
        CHECK(graphics::ResolveSamplerDesc(desc, 8).maxAnisotropy == 8);
    }
}

// 지형 설정(45.2.9절 TNR1b3 — 지형 3.8절 테이블): 강제 LOD −1·그림자 켬·나눔 켬이 기본이고(Renderer
// 시작 값과 같다), 준 값을 따르며, 강제 LOD는 −1…7 밖을 받지 않는다.
TEST(RendererSettings_TerrainDefaultsAndAssignment) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::TerrainRenderSettings terrain = render::TerrainRenderSettingsFromCVars();
        const render::TerrainRenderSettings start;
        CHECK(terrain.forcedLod == -1 && terrain.allowShadows && terrain.asyncLodComputation &&
              terrain.renderPolyte);
        CHECK(start.forcedLod == terrain.forcedLod && start.allowShadows == terrain.allowShadows &&
              start.asyncLodComputation == terrain.asyncLodComputation &&
              start.renderPolyte == terrain.renderPolyte);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(
            context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.forced_lod", "7"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.allow_shadows",
                                      "0"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "terrain.async_lod_computation", "0"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.render_polyte",
                                      "0"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::TerrainRenderSettings terrain = render::TerrainRenderSettingsFromCVars();
        CHECK(terrain.forcedLod == 7 && !terrain.allowShadows && !terrain.asyncLodComputation &&
              !terrain.renderPolyte);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.forced_lod", "8"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.forced_lod", "-2"));
    CHECK(
        !context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.allow_shadows", "2"));
}

// 반투명 조명 볼륨(52.5절 TLV1·52.6절 TLV2)은 UE 기본(켬·64·1500·5000·45°·10°·적응 끔·고정 끔·
// offset 0·batch 켬·정확한 rect 켬)이고 값을 따르며, Dim [4, 256]·거리 음수·FOV 89° 초과는 받지
// 않는다(UE clamp 대신 범위 — Dim 상한·FOV 상한은 이름 있는 차이).
TEST(RendererSettings_TranslucencyLightingVolumeDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::TranslucencyLightingVolumeSettings volume =
            render::TranslucencyLightingVolumeSettingsFromCVars();
        CHECK(volume.enabled && volume.dim == 64);
        CHECK(volume.innerDistance == 1500.0f && volume.outerDistance == 5000.0f);
        CHECK(volume.minFov == 45.0f && volume.fovSnapFactor == 10.0f);
        CHECK(!volume.adaptToPerspective && !volume.freezePosition);
        CHECK(volume.positionOffsetRadius == 0.0f);
        CHECK(volume.batch && volume.accurateRectLights && volume.injectDirectionalLightCsm);
        CHECK(volume.blur);
        CHECK(!volume.temporal && volume.historyWeight == 0.9f);
        CHECK(!volume.markVoxels);
        CHECK(!volume.visualize && volume.visualizeRadiusScale == 2.0f &&
              volume.visualizeCascadeIndex == -1);
        CHECK(!volume.debug);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.translucency_lighting_volume", "0"},
            {"render.translucency_lighting_volume.dim", "32"},
            {"render.translucency_lighting_volume.inner_distance", "1000"},
            {"render.translucency_lighting_volume.outer_distance", "3000"},
            {"render.translucency_lighting_volume.min_fov", "30"},
            {"render.translucency_lighting_volume.fov_snap_factor", "5"},
            {"render.translucency_lighting_volume.adapt_to_perspective", "1"},
            {"render.translucency_lighting_volume.debug.freeze_position", "1"},
            {"render.translucency_lighting_volume.position_offset_radius", "12.5"},
            {"render.translucency_lighting_volume.batch", "0"},
            {"render.translucency_lighting_volume.accurate_rect_lights", "0"},
            {"render.translucency_lighting_volume.inject_directional_light_csm", "0"},
            {"render.translucency_lighting_volume.blur", "0"},
            {"render.translucency_lighting_volume.temporal", "1"},
            {"render.translucency_lighting_volume.temporal.history_weight", "0.5"},
            {"render.translucency_lighting_volume.mark_voxels", "1"},
            {"render.translucency_lighting_volume.visualize", "1"},
            {"render.translucency_lighting_volume.visualize.radius_scale", "3.5"},
            {"render.translucency_lighting_volume.visualize_cascade_index", "1"},
            {"render.translucency_lighting_volume.debug", "1"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::TranslucencyLightingVolumeSettings volume =
            render::TranslucencyLightingVolumeSettingsFromCVars();
        CHECK(!volume.enabled && volume.dim == 32);
        CHECK(volume.innerDistance == 1000.0f && volume.outerDistance == 3000.0f);
        CHECK(volume.minFov == 30.0f && volume.fovSnapFactor == 5.0f);
        CHECK(volume.adaptToPerspective && volume.freezePosition);
        CHECK(volume.positionOffsetRadius == 12.5f);
        CHECK(!volume.batch && !volume.accurateRectLights && !volume.injectDirectionalLightCsm);
        CHECK(!volume.blur);
        CHECK(volume.temporal && volume.historyWeight == 0.5f);
        CHECK(volume.markVoxels);
        CHECK(volume.visualize && volume.visualizeRadiusScale == 3.5f &&
              volume.visualizeCascadeIndex == 1);
        CHECK(volume.debug);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.dim", "3"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.dim", "257"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.min_fov", "90"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.fov_snap_factor", "90"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.inner_distance", "-1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.position_offset_radius",
                                 "-1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.inject_directional_light_csm",
                                 "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.blur", "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.temporal", "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.temporal.history_weight",
                                 "1.5"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.mark_voxels", "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.visualize", "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.visualize.radius_scale",
                                 "-1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.visualize_cascade_index",
                                 "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.visualize_cascade_index",
                                 "-2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.translucency_lighting_volume.debug", "2"));
}

// 셰이더 print(52.12절 TLV7b1)는 기본값(글자 8·간격 0·8·문자 2048·선 1024·삼각형 1024·가려진 선
// 그림)이고 값을 따르며 범위 밖 값은 받지 않는다.
TEST(RendererSettings_DebugPrintDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::DebugPrintSettings print = render::DebugPrintSettingsFromCVars();
        CHECK(print.fontSize == 8 && print.fontSpacingX == 0 && print.fontSpacingY == 8);
        CHECK(print.maxCharacters == 2048 && print.maxLines == 1024 && print.maxTriangles == 1024);
        CHECK(print.drawOccludedLines);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {{"render.debug_print.font_size", "16"},
                                              {"render.debug_print.font_spacing_x", "1"},
                                              {"render.debug_print.font_spacing_y", "2"},
                                              {"render.debug_print.max_characters", "100"},
                                              {"render.debug_print.max_lines", "200"},
                                              {"render.debug_print.max_triangles", "300"},
                                              {"render.debug_print.draw_occluded_lines", "0"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::DebugPrintSettings print = render::DebugPrintSettingsFromCVars();
        CHECK(print.fontSize == 16 && print.fontSpacingX == 1 && print.fontSpacingY == 2);
        CHECK(print.maxCharacters == 100 && print.maxLines == 200 && print.maxTriangles == 300);
        CHECK(!print.drawOccludedLines);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const invalid[][2] = {{"render.debug_print.font_size", "0"},
                                      {"render.debug_print.font_size", "65"},
                                      {"render.debug_print.font_spacing_x", "-1"},
                                      {"render.debug_print.font_spacing_y", "65"},
                                      {"render.debug_print.max_characters", "65537"},
                                      {"render.debug_print.max_lines", "1048577"},
                                      {"render.debug_print.max_triangles", "-1"},
                                      {"render.debug_print.draw_occluded_lines", "2"}};
    for (const auto& assignment : invalid) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

} // namespace renderer_settings_tests_file
