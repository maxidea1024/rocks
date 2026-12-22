#include <Platform/Memory.h>
#include <TestSupport/Test.h>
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

bool SameText(const char* first, const char* second) noexcept {
    return first != nullptr && second != nullptr && rocks::platform::CStringEquals(first, second);
}

} // namespace post_process_view_tests_file

// override가 하나도 없으면 아무것도 바꾸지 않는다(호스트 값 유지).
TEST(PostProcessView_NoOverrideKeepsHostValues) {
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply result =
        rocks::ApplyPostProcessToView(rocks::PostProcessSettings(), post);
    CHECK(result.applied == 0u);
    CHECK(result.unsupported == 0u);
    CHECK(result.firstUnsupported == nullptr);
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
    CHECK(result.unsupported == 0u);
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
    settings.overrideAmbientOcclusionRadius = true;
    settings.ambientOcclusionRadius = 50.0f;
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    post.exposureMethod = rocks::render::AutoExposureMethod::Manual;
    const rocks::PostProcessViewApply result = rocks::ApplyPostProcessToView(settings, post);
    CHECK(result.applied == 14u);
    CHECK(result.unsupported == 0u);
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
    CHECK(result.applied == 9u && result.unsupported == 0u);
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

// 렌더러에 대응이 없는 override(bloom Convolution)는 옮기지 않고 센다. DOF 초점 거리·센서 폭,
// motion blur, 색수차·lens flare·film grain 세기는 옮긴다(Docs/Design/Renderer 51.5.2절
// PP2·51.6.2절 PP3·51.7.2절 PP4).
TEST(PostProcessView_UnsupportedCounted) {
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
    rocks::render::PostSettings post = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply result = rocks::ApplyPostProcessToView(settings, post);
    CHECK(result.unsupported == 1u);
    CHECK(result.applied == 11u);
    CHECK(post_process_view_tests_file::SameText(result.firstUnsupported, "BloomMethod"));
    // 노출 방식 Basic은 옮기고(51.4.2절 PP1b2) 지원하지 않는 값은 호스트 값을 바꾸지 않는다.
    CHECK(post.exposureMethod == rocks::render::AutoExposureMethod::Basic);
    CHECK(post.vignetteIntensity == 0.25f);
    CHECK(post.depthOfField.focalDistance == 250.0f && post.depthOfField.sensorWidth == 36.0f);
    CHECK(post.motionBlur.amount == 0.25f && post.motionBlur.max == 12.0f &&
          post.motionBlur.targetFps == 0 && post.motionBlur.perObjectSize == 3.0f);
    CHECK(post.lens.fringeIntensity == 2.0f && post.lens.lensFlareIntensity == 0.75f &&
          post.lens.filmGrainIntensity == 0.0f);

    // Basic 하나만 있으면 지원 안 함이 없다(렌더러 Basic 노출 — 51.4.2절 PP1b2).
    rocks::PostProcessSettings basic;
    basic.overrideAutoExposureMethod = true;
    basic.autoExposureMethod = rocks::AutoExposureMethod::Basic;
    rocks::render::PostSettings other = post_process_view_tests_file::HostPost();
    const rocks::PostProcessViewApply only = rocks::ApplyPostProcessToView(basic, other);
    CHECK(only.unsupported == 0u);
    CHECK(only.applied == 1u);
    CHECK(other.exposureMethod == rocks::render::AutoExposureMethod::Basic);
}
