#include <Core/Diagnostics/LogStructure.h>
#include <TestSupport/Test.h>
#include <World/PostProcess/PostProcessMatteBoxFlag.generated.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/PostProcess/PostProcessTypes.generated.h>
#include <WorldIntegration/Rendering/PostProcessView.h>

// World 후처리 값 → 장면 view 후처리 변환 시험이다(Docs/Design/EngineRuntime 28.4.1절).
namespace post_process_view_tests_file {

// 호스트가 미리 넣어 둔 값이다(override가 꺼진 필드는 이 값이 남아야 한다).
constexpr float HostBloomIntensity = 2.5f;
constexpr float HostVignette = 0.1f;
constexpr float HostExposureBias = -1.5f;

rocks::render::PostSettings HostPost() noexcept {
    rocks::render::PostSettings post;
    post.bloomIntensity = HostBloomIntensity;
    post.vignetteIntensity = HostVignette;
    post.exposureBias = HostExposureBias;
    post.temporalUpsampling = false;
    return post;
}

} // namespace post_process_view_tests_file

// override가 하나도 없으면 아무것도 바꾸지 않는다(호스트 값 유지).
TEST(PostProcessView_NoOverrideKeepsHostValues) {
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply result =
        rocks::ApplyPostProcessToView(rocks::PostProcessSettings(), post);
    CHECK(result.applied == 0u);
    CHECK(post.bloomIntensity == post_process_view_tests_file::HostBloomIntensity);
    CHECK(post.vignetteIntensity == post_process_view_tests_file::HostVignette);
    CHECK(post.exposureBias == post_process_view_tests_file::HostExposureBias);
    CHECK(!post.temporalUpsampling);
}

// 노출 계열 override는 모두 렌더 필드로 옮긴다(밝기 범위는 EV100 그대로, DOF 조리개는 수동 노출
// 조리개로).
TEST(PostProcessView_ExposureFieldsCopy) {
    rocks::PostProcessSettings settings;
    settings.overrideAutoExposureMethod = true;
    settings.autoExposureMethod = rocks::AutoExposureMethod::Manual;
    settings.overrideAutoExposureBias = true;
    settings.autoExposureBias = -2.0f;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = 1.5f;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = 1.5f;
    settings.overrideAutoExposureSpeedUp = true;
    settings.autoExposureSpeedUp = 5.0f;
    settings.overrideAutoExposureSpeedDown = true;
    settings.autoExposureSpeedDown = 0.5f;
    settings.overrideAutoExposureLowPercent = true;
    settings.autoExposureLowPercent = 20.0f;
    settings.overrideAutoExposureHighPercent = true;
    settings.autoExposureHighPercent = 80.0f;
    settings.overrideAutoExposureApplyPhysicalCameraExposure = true;
    settings.autoExposureApplyPhysicalCameraExposure = false;
    settings.overrideCameraShutterSpeed = true;
    settings.cameraShutterSpeed = 250.0f;
    settings.overrideCameraIso = true;
    settings.cameraIso = 400.0f;
    settings.overrideDepthOfFieldFstop = true;
    settings.depthOfFieldFstop = 11.0f;
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply result = rocks::ApplyPostProcessToView(settings, post);
    CHECK(result.applied == 12u);
    CHECK(post.exposureMethod == rocks::render::AutoExposureMethod::Manual);
    CHECK(post.exposureBias == -2.0f);
    CHECK(post.exposureMinEv100 == 1.5f);
    CHECK(post.exposureMaxEv100 == 1.5f);
    CHECK(post.exposureSpeedUp == 5.0f);
    CHECK(post.exposureSpeedDown == 0.5f);
    CHECK(post.exposureLowPercent == 20.0f);
    CHECK(post.exposureHighPercent == 80.0f);
    CHECK(!post.applyPhysicalCameraExposure);
    CHECK(post.cameraShutterSpeed == 250.0f);
    CHECK(post.cameraIso == 400.0f);
    CHECK(post.cameraFstop == 11.0f);
    // 노출 밖 필드는 호스트 값 그대로다.
    CHECK(post.bloomIntensity == post_process_view_tests_file::HostBloomIntensity);
}

// filmic·bloom·vignette·AO override를 옮기고, 같은 방식(Filmic·Standard·Histogram) override는
// 옮긴 것으로 센다.
TEST(PostProcessView_FilmBloomVignetteAoCopy) {
    rocks::PostProcessSettings settings;
    settings.overrideTonemappingMethod = true;
    settings.tonemappingMethod = rocks::TonemappingMethod::Filmic;
    settings.overrideFilmSlope = true;
    settings.filmSlope = 0.7f;
    settings.overrideFilmToe = true;
    settings.filmToe = 0.4f;
    settings.overrideFilmShoulder = true;
    settings.filmShoulder = 0.3f;
    settings.overrideFilmBlackClip = true;
    settings.filmBlackClip = 0.01f;
    settings.overrideFilmWhiteClip = true;
    settings.filmWhiteClip = 0.05f;
    settings.overrideBloomMethod = true;
    settings.bloomMethod = rocks::BloomMethod::Standard;
    settings.overrideBloomIntensity = true;
    settings.bloomIntensity = 0.0f;
    settings.overrideBloomThreshold = true;
    settings.bloomThreshold = 1.0f;
    settings.overrideBloomSizeScale = true;
    settings.bloomSizeScale = 2.0f;
    settings.overrideAutoExposureMethod = true;
    settings.autoExposureMethod = rocks::AutoExposureMethod::Histogram;
    settings.overrideVignetteIntensity = true;
    settings.vignetteIntensity = 0.0f;
    settings.overrideAmbientOcclusionIntensity = true;
    settings.ambientOcclusionIntensity = 1.0f;
    settings.overrideAmbientOcclusionStaticFraction = true;
    settings.ambientOcclusionStaticFraction = 0.25f;
    settings.overrideAmbientOcclusionRadius = true;
    settings.ambientOcclusionRadius = 50.0f;
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    post.exposureMethod = rocks::render::AutoExposureMethod::Manual;
    const rocks::PostProcessViewApply result = rocks::ApplyPostProcessToView(settings, post);
    CHECK(result.applied == 15u);
    CHECK(post.filmSlope == 0.7f);
    CHECK(post.filmToe == 0.4f);
    CHECK(post.filmShoulder == 0.3f);
    CHECK(post.filmBlackClip == 0.01f);
    CHECK(post.filmWhiteClip == 0.05f);
    CHECK(post.bloomIntensity == 0.0f);
    CHECK(post.bloomThreshold == 1.0f);
    CHECK(post.bloomSizeScale == 2.0f);
    CHECK(post.exposureMethod == rocks::render::AutoExposureMethod::Histogram);
    CHECK(post.vignetteIntensity == 0.0f);
    CHECK(post.ambientOcclusionIntensity == 1.0f);
    CHECK(post.ambientOcclusionStaticFraction == 0.25f);
    CHECK(post.ambientOcclusionRadius == 50.0f);
    // 노출 bias는 override가 없어 호스트 값이다.
    CHECK(post.exposureBias == post_process_view_tests_file::HostExposureBias);
}

// 흰색 균형·전체 색 보정·톤 매핑 방식을 옮긴다(Docs/Design/Renderer 51.8.2절 PP5a).
TEST(PostProcessView_ColorCopy) {
    rocks::PostProcessSettings settings;
    settings.overrideTemperatureType = true;
    settings.temperatureType = rocks::TemperatureMethod::ColorTemperature;
    settings.overrideWhiteTemp = true;
    settings.whiteTemp = 4000.0f;
    settings.overrideWhiteTint = true;
    settings.whiteTint = -0.25f;
    settings.overrideColorSaturation = true;
    settings.colorSaturation = rocks::Vec4d(0.5, 1.0, 1.5, 2.0);
    settings.overrideColorContrast = true;
    settings.colorContrast = rocks::Vec4d(1.25, 1.0, 1.0, 1.0);
    settings.overrideColorGamma = true;
    settings.colorGamma = rocks::Vec4d(1.0, 0.75, 1.0, 1.0);
    settings.overrideColorGain = true;
    settings.colorGain = rocks::Vec4d(1.0, 1.0, 0.5, 1.0);
    settings.overrideColorOffset = true;
    settings.colorOffset = rocks::Vec4d(0.0, 0.0, 0.0, 0.125);
    settings.overrideTonemappingMethod = true;
    settings.tonemappingMethod = rocks::TonemappingMethod::StandardAces;
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply result = rocks::ApplyPostProcessToView(settings, post);
    CHECK(result.applied == 9u);
    rocks::render::PostColorSettings expected;
    expected.temperatureMethod = rocks::render::TemperatureMethod::ColorTemperature;
    expected.whiteTemperature = 4000.0f;
    expected.whiteTint = -0.25f;
    expected.global.saturation[0] = 0.5f;
    expected.global.saturation[2] = 1.5f;
    expected.global.saturation[3] = 2.0f;
    expected.global.contrast[0] = 1.25f;
    expected.global.gamma[1] = 0.75f;
    expected.global.gain[2] = 0.5f;
    expected.global.offset[3] = 0.125f;
    expected.tonemappingMethod = rocks::render::TonemappingMethod::StandardAces;
    CHECK(post.color == expected);

    // World는 0 이하의 색온도도 받는다. 렌더러가 받는 가장 낮은 값이 된다.
    settings.whiteTemp = -1.0f;
    (void)rocks::ApplyPostProcessToView(settings, post);
    CHECK(post.color.whiteTemperature == 1.0f);
}

// bloom 방식, 노출 방식, DOF 초점 거리·센서 폭, motion blur, 색수차·lens flare·film grain 세기를
// 옮긴다(Docs/Design/Renderer 51.4.2절 PP1b2·51.5.2절 PP2·51.6.2절 PP3·51.7.2절 PP4·51.8.11절
// PP5c).
TEST(PostProcessView_BloomLensDepthOfFieldAndMotionCopied) {
    rocks::PostProcessSettings settings;
    settings.overrideBloomMethod = true;
    settings.bloomMethod = rocks::BloomMethod::Convolution;
    settings.overrideAutoExposureMethod = true;
    settings.autoExposureMethod = rocks::AutoExposureMethod::Basic;
    settings.overrideSceneFringeIntensity = true;
    settings.sceneFringeIntensity = 2.0f;
    settings.overrideLensFlareIntensity = true;
    settings.lensFlareIntensity = 0.75f;
    settings.overrideFilmGrainIntensity = true;
    // World는 음수도 받는다. 렌더러에는 끔이다.
    settings.filmGrainIntensity = -1.0f;
    settings.overrideDepthOfFieldFocalDistance = true;
    settings.depthOfFieldFocalDistance = 250.0f;
    settings.overrideDepthOfFieldSensorWidth = true;
    settings.depthOfFieldSensorWidth = 36.0f;
    settings.overrideMotionBlurAmount = true;
    settings.motionBlurAmount = 0.25f;
    settings.overrideMotionBlurMax = true;
    settings.motionBlurMax = 12.0f;
    settings.overrideMotionBlurTargetFps = true;
    settings.motionBlurTargetFps = 0;
    settings.overrideMotionBlurPerObjectSize = true;
    settings.motionBlurPerObjectSize = 3.0f;
    settings.overrideVignetteIntensity = true;
    settings.vignetteIntensity = 0.25f;
    // 부호 있는 값의 32 bit가 그대로 간다(51.9.7절 PP6d).
    settings.overrideUserFlags = true;
    settings.userFlags = -2;
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply result = rocks::ApplyPostProcessToView(settings, post);
    CHECK(result.applied == 13u);
    CHECK(post.userFlags == 0xfffffffeu);
    CHECK(post.bloomMethod == rocks::render::BloomMethod::Convolution);
    CHECK(post.exposureMethod == rocks::render::AutoExposureMethod::Basic);
    CHECK(post.vignetteIntensity == 0.25f);
    CHECK(post.depthOfField.focalDistance == 250.0f && post.depthOfField.sensorWidth == 36.0f);
    CHECK(post.motionBlur.amount == 0.25f && post.motionBlur.max == 12.0f &&
          post.motionBlur.targetFps == 0 && post.motionBlur.perObjectSize == 3.0f);
    CHECK(post.lens.fringeIntensity == 2.0f && post.lens.lensFlareIntensity == 0.75f &&
          post.lens.filmGrainIntensity == 0.0f);

    // Basic 하나만 있어도 같다(51.4.2절 PP1b2).
    rocks::PostProcessSettings basic;
    basic.overrideAutoExposureMethod = true;
    basic.autoExposureMethod = rocks::AutoExposureMethod::Basic;
    rocks::render::PostSettings other = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply only = rocks::ApplyPostProcessToView(basic, other);
    CHECK(only.applied == 1u);
    CHECK(other.exposureMethod == rocks::render::AutoExposureMethod::Basic);
}

namespace {

// 리플렉션으로 표지를 모두 켜고 센다.
struct EnableEveryPostProcessOverride {
    rocks::uint32 count = 0;

    template <class T>
    void Field(rocks::LogStaticName, const T&) noexcept {
    }

    // 값이 bool인 필드는 이름으로 가른다.
    void Field(rocks::LogStaticName name, const bool& member) noexcept {
        if (name.View().StartsWith(rocks::StringView("override"))) {
            // member는 시험이 만든 non-const 설정의 필드다.
            const_cast<bool&>(member) = true;
            ++count;
        }
    }
};

} // namespace

// 표지마다 옮기는 곳이 하나씩 있다. 필드를 더하고 view 복사를 빠뜨리면 수가 어긋난다. 기본값을 모두
// 옮겨도 렌더 기본값은 lens flare 세기만 달라진다(UE도 생성자 기본과 프로젝트 기본이 다르다).
TEST(PostProcessView_EveryOverrideIsCopied) {
    rocks::PostProcessSettings settings;
    EnableEveryPostProcessOverride visitor;
    rocks::GeneratedType<rocks::PostProcessSettings>::VisitFields(settings, visitor);
    rocks::render::PostSettings post;
    const rocks::PostProcessViewApply result = rocks::ApplyPostProcessToView(settings, post);
    CHECK(visitor.count > 0u && result.applied == visitor.count);

    const rocks::render::PostSettings initial;
    CHECK(post.color == initial.color && post.motionBlur == initial.motionBlur);
    for (rocks::uint32 stage = 0; stage < rocks::render::PostSettings::BloomStageCount; ++stage) {
        CHECK(post.bloomSizes[stage] == initial.bloomSizes[stage]);
        CHECK(post.bloomTints[stage][2] == initial.bloomTints[stage][2]);
    }

    for (rocks::uint32 index = 0; index < rocks::render::PostLensSettings::LensFlareCount;
         ++index) {
        CHECK(post.lens.lensFlareTints[index] == initial.lens.lensFlareTints[index]);
    }

    CHECK(post.lens.lensFlareIntensity == 1.0f && initial.lens.lensFlareIntensity == 0.0f);
    CHECK(post.depthOfField.minFstop == initial.depthOfField.minFstop);
    CHECK(post.depthOfField.vignetteSize == initial.depthOfField.vignetteSize);
    CHECK(post.histogramLogMax == initial.histogramLogMax);
    CHECK(post.ambientOcclusionMipBlend == initial.ambientOcclusionMipBlend);
    CHECK(post.reflectionMethod == initial.reflectionMethod);
    CHECK(post.radia == initial.radia);
    CHECK(post.pathTracing == initial.pathTracing);
}

TEST(PostProcessView_CopiesTheRayTracedReflectionSettings) {
    rocks::PostProcessSettings settings;
    settings.radiaRayLightingMode = rocks::RadiaRayLightingMode::HitLighting;
    settings.radiaReflectionMaxBounces = 3;
    rocks::render::PostSettings post;
    CHECK(rocks::ApplyPostProcessToView(settings, post).applied == 0u);
    CHECK(post.radia == rocks::render::PostRadiaSettings{});
    settings.overrideRadiaRayLightingMode = true;
    settings.overrideRadiaReflectionMaxBounces = true;
    CHECK(rocks::ApplyPostProcessToView(settings, post).applied == 2u);
    CHECK(post.radia.rayLighting == rocks::render::RadiaRayLightingMode::HitLighting);
    CHECK(post.radia.reflectionMaxBounces == 3u);
}

TEST(PostProcessView_CopiesTheRayTracedGiBounces) {
    rocks::PostProcessSettings settings;
    settings.rayTracedGiMaxBounces = 4;
    rocks::render::PostSettings post;
    CHECK(rocks::ApplyPostProcessToView(settings, post).applied == 0u);
    CHECK(post.rayTracedGiMaxBounces == 1u);
    settings.overrideRayTracedGiMaxBounces = true;
    CHECK(rocks::ApplyPostProcessToView(settings, post).applied == 1u);
    CHECK(post.rayTracedGiMaxBounces == 4u);
}

// 몫은 저마다 켜고 끈다. 서로 바뀌어 옮겨지지 않는지도 하나씩 꺼 보며 확인한다.
TEST(PostProcessView_CopiesThePathTracingSettings) {
    rocks::PostProcessSettings settings;
    settings.pathTracingMaxPathIntensity = 8.0f;
    settings.pathTracingEnableEmissiveMaterials = false;
    settings.pathTracingEnableReferenceDepthOfField = true;
    settings.pathTracingEnableReferenceAtmosphere = true;
    settings.pathTracingEnableDenoiser = false;
    rocks::render::PostSettings post;
    CHECK(rocks::ApplyPostProcessToView(settings, post).applied == 0u);
    CHECK(post.pathTracing == rocks::render::PostPathTracingSettings{});
    settings.overridePathTracingMaxPathIntensity = true;
    settings.overridePathTracingEnableEmissiveMaterials = true;
    settings.overridePathTracingEnableReferenceDepthOfField = true;
    settings.overridePathTracingEnableReferenceAtmosphere = true;
    settings.overridePathTracingEnableDenoiser = true;
    CHECK(rocks::ApplyPostProcessToView(settings, post).applied == 5u);
    CHECK(post.pathTracing.maxPathIntensity == 8.0f && !post.pathTracing.emissiveMaterials);
    CHECK(post.pathTracing.referenceDepthOfField && !post.pathTracing.denoiser);
    CHECK(post.pathTracing.referenceAtmosphere);

    using Parts = rocks::render::PostPathTracingParts;
    using Settings = rocks::PostProcessSettings;
    struct Pair {
        bool Settings::* overridden;
        bool Settings::* value;
        bool Parts::* part;
    };

    const Pair pairs[] = {{&Settings::overridePathTracingIncludeEmissive,
                           &Settings::pathTracingIncludeEmissive, &Parts::emissive},
                          {&Settings::overridePathTracingIncludeDiffuse,
                           &Settings::pathTracingIncludeDiffuse, &Parts::diffuse},
                          {&Settings::overridePathTracingIncludeSpecular,
                           &Settings::pathTracingIncludeSpecular, &Parts::specular},
                          {&Settings::overridePathTracingIncludeVolume,
                           &Settings::pathTracingIncludeVolume, &Parts::volume},
                          {&Settings::overridePathTracingIncludeIndirectDiffuse,
                           &Settings::pathTracingIncludeIndirectDiffuse, &Parts::indirectDiffuse},
                          {&Settings::overridePathTracingIncludeIndirectSpecular,
                           &Settings::pathTracingIncludeIndirectSpecular, &Parts::indirectSpecular},
                          {&Settings::overridePathTracingIncludeIndirectVolume,
                           &Settings::pathTracingIncludeIndirectVolume, &Parts::indirectVolume}};
    for (const Pair& pair : pairs) {
        Settings one;
        one.*pair.overridden = true;
        one.*pair.value = false;
        rocks::render::PostSettings view;
        CHECK(rocks::ApplyPostProcessToView(one, view).applied == 1u);
        Parts expected;
        expected.*pair.part = false;
        CHECK(view.pathTracing.parts == expected);
    }
}

// 렌더러가 거부하는 값은 받는 가장 가까운 값이 된다(Docs/Design/Renderer 51.9.2절).
TEST(PostProcessView_ValuesOutsideTheRendererRangeAreClamped) {
    rocks::PostProcessSettings settings;
    settings.overrideBloomConvolutionSize = true;
    settings.bloomConvolutionSize = 4.0f;
    settings.overrideBloomConvolutionPreFilterMin = true;
    settings.bloomConvolutionPreFilterMin = -2.0f;
    settings.overrideDepthOfFieldAspectRatioScalar = true;
    settings.depthOfFieldAspectRatioScalar = 0.0f;
    settings.overrideFilmGrainScale = true;
    settings.filmGrainScale = rocks::Vec2d(-1.0, 2.0);
    settings.overrideSceneColorTint = true;
    settings.sceneColorTint = rocks::LinearColor(-1.0f, 0.5f, 2.0f);
    settings.overrideLensFlareTints = true;
    settings.lensFlareTints[1] = rocks::LinearColor(0.25f, 0.5f, 0.75f, 0.1f);
    settings.overrideDepthOfFieldMatteBoxFlags = true;
    settings.depthOfFieldMatteBoxFlags[0].roll = 90.0f;
    rocks::render::PostSettings post;
    CHECK(rocks::ApplyPostProcessToView(settings, post).applied == 7u);
    CHECK(post.convolutionBloom.size == 1.0f && post.convolutionBloom.preFilterMin == 0.0f);
    CHECK(post.depthOfField.aspectRatioScalar > 0.0f);
    CHECK(post.lens.filmGrainScale[0] == 0.0f && post.lens.filmGrainScale[1] == 2.0f);
    CHECK(post.lens.sceneColorTint[0] == 0.0f && post.lens.sceneColorTint[2] == 2.0f);
    CHECK(post.lens.lensFlareTints[1].color[1] == 0.5f &&
          post.lens.lensFlareTints[1].position == 0.1f);
    CHECK(post.depthOfField.matteBoxFlags[0].roll == 90.0f);
}
