#include <WorldIntegration/Rendering/PostProcessView.h>

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <World/PostProcess/PostProcessVolumeBlending.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/PostProcessDefaults.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// World 후처리 값 → 장면 view 후처리 변환이다(Docs/Design/EngineRuntime 28.4.1절).
namespace rocks {

namespace {

// 옮긴 필드를 세는 도우미다.
struct PostProcessViewCounter {
    PostProcessViewApply result;

    template <class T>
    void Copy(bool overridden, const T& from, T& to) noexcept {
        if (overridden) {
            to = from;
            ++result.applied;
        }
    }

    void Copy(bool overridden, const Vec4d& from, float (&to)[4]) noexcept {
        if (overridden) {
            to[0] = static_cast<float>(from.x);
            to[1] = static_cast<float>(from.y);
            to[2] = static_cast<float>(from.z);
            to[3] = static_cast<float>(from.w);
            ++result.applied;
        }
    }

    void Copy(bool overridden, const Vec2d& from, float (&to)[2]) noexcept {
        if (overridden) {
            to[0] = static_cast<float>(from.x);
            to[1] = static_cast<float>(from.y);
            ++result.applied;
        }
    }

    void Copy(bool overridden, const LinearColor& from, float (&to)[3]) noexcept {
        if (overridden) {
            to[0] = from.r;
            to[1] = from.g;
            to[2] = from.b;
            ++result.applied;
        }
    }

    // 렌더러가 음수를 거부하는 크기와 색이다.
    void CopyPositive(bool overridden, const Vec2d& from, float (&to)[2]) noexcept {
        Copy(overridden, Vec2d(math::Max(from.x, 0.0), math::Max(from.y, 0.0)), to);
    }

    void CopyPositive(bool overridden, const LinearColor& from, float (&to)[3]) noexcept {
        Copy(overridden,
             LinearColor(math::Max(from.r, 0.0f), math::Max(from.g, 0.0f), math::Max(from.b, 0.0f),
                         from.a),
             to);
    }

    // World와 렌더러가 같은 순서로 갖는 enum이다(아래 static_assert).
    template <class From, class To>
    void CopyEnum(bool overridden, From from, To& to) noexcept {
        Copy(overridden, static_cast<To>(from), to);
    }

    // World는 음수 세기도 받지만 렌더러는 거부한다. 음수는 끔이다.
    void CopyIntensity(bool overridden, float from, float& to) noexcept {
        Copy(overridden, math::Max(from, 0.0f), to);
    }
};

// 렌더러는 0 이하의 색온도를 거부한다.
constexpr float MinWhiteTemperature = 1.0f;
// 렌더러는 0 이하의 종횡비 배율을 거부한다.
constexpr float MinAspectRatioScalar = 0.001f;

// CopyEnum으로 옮기는 enum의 순서가 같은지다.
template <class From, class To>
constexpr bool SamePostProcessEnumerator(From from, To to) noexcept {
    return static_cast<uint8>(from) == static_cast<uint8>(to);
}

static_assert(SamePostProcessEnumerator(LocalExposureMethod::Bilateral,
                                        render::LocalExposureMethod::Bilateral));
static_assert(SamePostProcessEnumerator(LocalExposureMethod::Fusion,
                                        render::LocalExposureMethod::Fusion));
static_assert(SamePostProcessEnumerator(VignetteType::CosineFourthLaw,
                                        render::VignetteType::CosineFourthLaw));
static_assert(SamePostProcessEnumerator(VignetteType::Texture, render::VignetteType::Texture));
static_assert(SamePostProcessEnumerator(VignetteType::Oval, render::VignetteType::Oval));
static_assert(SamePostProcessEnumerator(DynamicGlobalIlluminationMethod::None,
                                        render::DynamicGiMethod::None));
static_assert(SamePostProcessEnumerator(DynamicGlobalIlluminationMethod::VoxelConeTracing,
                                        render::DynamicGiMethod::VoxelConeTracing));
static_assert(SamePostProcessEnumerator(DynamicGlobalIlluminationMethod::Radia,
                                        render::DynamicGiMethod::Radia));
static_assert(SamePostProcessEnumerator(DynamicGlobalIlluminationMethod::RayTraced,
                                        render::DynamicGiMethod::RayTraced));
static_assert(SamePostProcessEnumerator(ReflectionMethod::None, render::ReflectionMethod::None));
static_assert(SamePostProcessEnumerator(ReflectionMethod::ScreenSpace,
                                        render::ReflectionMethod::ScreenSpace));
static_assert(SamePostProcessEnumerator(ReflectionMethod::Radia, render::ReflectionMethod::Radia));
static_assert(SamePostProcessEnumerator(ReflectionMethod::RayTraced,
                                        render::ReflectionMethod::RayTraced));
static_assert(SamePostProcessEnumerator(RadiaRayLightingMode::Default,
                                        render::RadiaRayLightingMode::Default));
static_assert(SamePostProcessEnumerator(RadiaRayLightingMode::SurfaceCache,
                                        render::RadiaRayLightingMode::SurfaceCache));
static_assert(SamePostProcessEnumerator(RadiaRayLightingMode::HitLightingForReflections,
                                        render::RadiaRayLightingMode::HitLightingForReflections));
static_assert(SamePostProcessEnumerator(RadiaRayLightingMode::HitLighting,
                                        render::RadiaRayLightingMode::HitLighting));

} // namespace

PostProcessViewApply ApplyPostProcessToView(const PostProcessSettings& settings,
                                            render::PostSettings& post) noexcept {
    PostProcessViewCounter counter;
    const PostProcessSettings& s = settings;

    // 흰색 균형과 전체 색 보정, 톤 매핑 방식이다(Docs/Design/Renderer 51.8.2절 PP5a).
    render::PostColorSettings& color = post.color;
    counter.Copy(s.overrideTemperatureType,
                 s.temperatureType == TemperatureMethod::WhiteBalance
                     ? render::TemperatureMethod::WhiteBalance
                     : render::TemperatureMethod::ColorTemperature,
                 color.temperatureMethod);
    counter.Copy(s.overrideWhiteTemp, math::Max(s.whiteTemp, MinWhiteTemperature),
                 color.whiteTemperature);
    counter.Copy(s.overrideWhiteTint, s.whiteTint, color.whiteTint);
    counter.Copy(s.overrideColorSaturation, s.colorSaturation, color.global.saturation);
    counter.Copy(s.overrideColorContrast, s.colorContrast, color.global.contrast);
    counter.Copy(s.overrideColorGamma, s.colorGamma, color.global.gamma);
    counter.Copy(s.overrideColorGain, s.colorGain, color.global.gain);
    counter.Copy(s.overrideColorOffset, s.colorOffset, color.global.offset);
    counter.Copy(s.overrideTonemappingMethod,
                 s.tonemappingMethod == TonemappingMethod::Filmic
                     ? render::TonemappingMethod::Filmic
                     : render::TonemappingMethod::StandardAces,
                 color.tonemappingMethod);

    counter.Copy(s.overrideFilmSlope, s.filmSlope, post.filmSlope);
    counter.Copy(s.overrideFilmToe, s.filmToe, post.filmToe);
    counter.Copy(s.overrideFilmShoulder, s.filmShoulder, post.filmShoulder);
    counter.Copy(s.overrideFilmBlackClip, s.filmBlackClip, post.filmBlackClip);
    counter.Copy(s.overrideFilmWhiteClip, s.filmWhiteClip, post.filmWhiteClip);
    counter.CopyIntensity(s.overrideSceneFringeIntensity, s.sceneFringeIntensity,
                          post.lens.fringeIntensity);

    // bloom 방식은 이름대로 옮긴다(UE BM_SOG·BM_FFT — Docs/Design/Renderer 51.8.11절 PP5c).
    counter.Copy(s.overrideBloomMethod,
                 s.bloomMethod == BloomMethod::Convolution ? render::BloomMethod::Convolution
                                                           : render::BloomMethod::Standard,
                 post.bloomMethod);

    counter.Copy(s.overrideBloomIntensity, s.bloomIntensity, post.bloomIntensity);
    counter.Copy(s.overrideBloomThreshold, s.bloomThreshold, post.bloomThreshold);
    counter.Copy(s.overrideBloomSizeScale, s.bloomSizeScale, post.bloomSizeScale);

    // 노출 방식은 이름대로 옮긴다(UE AEM_Basic — Docs/Design/Renderer 51.4.2절 PP1b2).
    if (s.overrideAutoExposureMethod) {
        switch (s.autoExposureMethod) {
        case AutoExposureMethod::Histogram:
            post.exposureMethod = render::AutoExposureMethod::Histogram;
            ++counter.result.applied;
            break;
        case AutoExposureMethod::Manual:
            post.exposureMethod = render::AutoExposureMethod::Manual;
            ++counter.result.applied;
            break;
        case AutoExposureMethod::Basic:
            post.exposureMethod = render::AutoExposureMethod::Basic;
            ++counter.result.applied;
            break;
        }
    }

    counter.Copy(s.overrideAutoExposureBias, s.autoExposureBias, post.exposureBias);
    counter.Copy(s.overrideAutoExposureMinBrightness, s.autoExposureMinBrightness,
                 post.exposureMinEv100);
    counter.Copy(s.overrideAutoExposureMaxBrightness, s.autoExposureMaxBrightness,
                 post.exposureMaxEv100);
    counter.Copy(s.overrideAutoExposureSpeedUp, s.autoExposureSpeedUp, post.exposureSpeedUp);
    counter.Copy(s.overrideAutoExposureSpeedDown, s.autoExposureSpeedDown, post.exposureSpeedDown);
    counter.Copy(s.overrideAutoExposureLowPercent, s.autoExposureLowPercent,
                 post.exposureLowPercent);
    counter.Copy(s.overrideAutoExposureHighPercent, s.autoExposureHighPercent,
                 post.exposureHighPercent);
    counter.Copy(s.overrideAutoExposureApplyPhysicalCameraExposure,
                 s.autoExposureApplyPhysicalCameraExposure, post.applyPhysicalCameraExposure);
    counter.Copy(s.overrideCameraShutterSpeed, s.cameraShutterSpeed, post.cameraShutterSpeed);
    counter.Copy(s.overrideCameraIso, s.cameraIso, post.cameraIso);
    // UE도 수동 노출에 DOF 조리개를 쓴다(PostProcess/PostProcessEyeAdaptation.cpp
    // GetEyeAdaptationParameters — DepthOfFieldFstop).
    counter.Copy(s.overrideDepthOfFieldFstop, s.depthOfFieldFstop, post.cameraFstop);

    counter.CopyIntensity(s.overrideLensFlareIntensity, s.lensFlareIntensity,
                          post.lens.lensFlareIntensity);
    counter.Copy(s.overrideVignetteIntensity, s.vignetteIntensity, post.vignetteIntensity);
    counter.CopyIntensity(s.overrideFilmGrainIntensity, s.filmGrainIntensity,
                          post.lens.filmGrainIntensity);
    counter.Copy(s.overrideAmbientOcclusionIntensity, s.ambientOcclusionIntensity,
                 post.ambientOcclusionIntensity);
    counter.Copy(s.overrideAmbientOcclusionStaticFraction, s.ambientOcclusionStaticFraction,
                 post.ambientOcclusionStaticFraction);
    counter.Copy(s.overrideAmbientOcclusionRadius, s.ambientOcclusionRadius,
                 post.ambientOcclusionRadius);

    // DOF 초점 거리(cm)·센서 폭(mm)이다(Docs/Design/Renderer 51.5.2절 PP2).
    counter.Copy(s.overrideDepthOfFieldFocalDistance, s.depthOfFieldFocalDistance,
                 post.depthOfField.focalDistance);
    counter.Copy(s.overrideDepthOfFieldSensorWidth, s.depthOfFieldSensorWidth,
                 post.depthOfField.sensorWidth);
    // motion blur 세기·최대 길이(화면 폭 %)·목표 프레임 속도·물체 크기 문턱이다(Renderer 51.6.2절
    // PP3).
    counter.Copy(s.overrideMotionBlurAmount, s.motionBlurAmount, post.motionBlur.amount);
    counter.Copy(s.overrideMotionBlurMax, s.motionBlurMax, post.motionBlur.max);
    counter.Copy(s.overrideMotionBlurTargetFps, s.motionBlurTargetFps, post.motionBlur.targetFps);
    counter.Copy(s.overrideMotionBlurPerObjectSize, s.motionBlurPerObjectSize,
                 post.motionBlur.perObjectSize);
    counter.Copy(s.overrideUserFlags, static_cast<uint32>(s.userFlags), post.userFlags);

    // 어두운·중간·밝은 구간의 색 보정과 구간 경계다. 전체 보정에 곱한다(offset은 더한다).
    counter.Copy(s.overrideColorSaturationShadows, s.colorSaturationShadows,
                 post.color.shadows.saturation);
    counter.Copy(s.overrideColorContrastShadows, s.colorContrastShadows,
                 post.color.shadows.contrast);
    counter.Copy(s.overrideColorGammaShadows, s.colorGammaShadows, post.color.shadows.gamma);
    counter.Copy(s.overrideColorGainShadows, s.colorGainShadows, post.color.shadows.gain);
    counter.Copy(s.overrideColorOffsetShadows, s.colorOffsetShadows, post.color.shadows.offset);
    counter.Copy(s.overrideColorSaturationMidtones, s.colorSaturationMidtones,
                 post.color.midtones.saturation);
    counter.Copy(s.overrideColorContrastMidtones, s.colorContrastMidtones,
                 post.color.midtones.contrast);
    counter.Copy(s.overrideColorGammaMidtones, s.colorGammaMidtones, post.color.midtones.gamma);
    counter.Copy(s.overrideColorGainMidtones, s.colorGainMidtones, post.color.midtones.gain);
    counter.Copy(s.overrideColorOffsetMidtones, s.colorOffsetMidtones, post.color.midtones.offset);
    counter.Copy(s.overrideColorSaturationHighlights, s.colorSaturationHighlights,
                 post.color.highlights.saturation);
    counter.Copy(s.overrideColorContrastHighlights, s.colorContrastHighlights,
                 post.color.highlights.contrast);
    counter.Copy(s.overrideColorGammaHighlights, s.colorGammaHighlights,
                 post.color.highlights.gamma);
    counter.Copy(s.overrideColorGainHighlights, s.colorGainHighlights, post.color.highlights.gain);
    counter.Copy(s.overrideColorOffsetHighlights, s.colorOffsetHighlights,
                 post.color.highlights.offset);
    counter.Copy(s.overrideColorCorrectionShadowsMax, s.colorCorrectionShadowsMax,
                 post.color.shadowsMax);
    counter.Copy(s.overrideColorCorrectionHighlightsMin, s.colorCorrectionHighlightsMin,
                 post.color.highlightsMin);
    counter.Copy(s.overrideColorCorrectionHighlightsMax, s.colorCorrectionHighlightsMax,
                 post.color.highlightsMax);
    counter.Copy(s.overrideBlueCorrection, s.blueCorrection, post.blueCorrection);
    counter.Copy(s.overrideExpandGamut, s.expandGamut, post.expandGamut);
    counter.Copy(s.overrideToneCurveAmount, s.toneCurveAmount, post.toneCurveAmount);
    counter.CopyPositive(s.overrideSceneColorTint, s.sceneColorTint, post.lens.sceneColorTint);
    counter.CopyIntensity(s.overrideChromaticAberrationStartOffset,
                          s.chromaticAberrationStartOffset, post.lens.fringeStartOffset);

    // Gaussian 단마다 크기(화면 폭 %)와 색, convolution 커널의 세기·크기·앞 필터다.
    counter.Copy(s.overrideBloomGaussianIntensity, s.bloomGaussianIntensity,
                 post.bloomGaussianIntensity);
    counter.Copy(s.overrideBloom1Size, s.bloom1Size, post.bloomSizes[0]);
    counter.Copy(s.overrideBloom1Tint, s.bloom1Tint, post.bloomTints[0]);
    counter.Copy(s.overrideBloom2Size, s.bloom2Size, post.bloomSizes[1]);
    counter.Copy(s.overrideBloom2Tint, s.bloom2Tint, post.bloomTints[1]);
    counter.Copy(s.overrideBloom3Size, s.bloom3Size, post.bloomSizes[2]);
    counter.Copy(s.overrideBloom3Tint, s.bloom3Tint, post.bloomTints[2]);
    counter.Copy(s.overrideBloom4Size, s.bloom4Size, post.bloomSizes[3]);
    counter.Copy(s.overrideBloom4Tint, s.bloom4Tint, post.bloomTints[3]);
    counter.Copy(s.overrideBloom5Size, s.bloom5Size, post.bloomSizes[4]);
    counter.Copy(s.overrideBloom5Tint, s.bloom5Tint, post.bloomTints[4]);
    counter.Copy(s.overrideBloom6Size, s.bloom6Size, post.bloomSizes[5]);
    counter.Copy(s.overrideBloom6Tint, s.bloom6Tint, post.bloomTints[5]);
    counter.Copy(s.overrideBloomConvolutionIntensity, s.bloomConvolutionIntensity,
                 post.convolutionBloom.intensity);
    counter.Copy(s.overrideBloomConvolutionScatterDispersion, s.bloomConvolutionScatterDispersion,
                 post.convolutionBloom.scatterDispersion);
    counter.Copy(s.overrideBloomConvolutionSize, math::Clamp(s.bloomConvolutionSize, 0.0f, 1.0f),
                 post.convolutionBloom.size);
    counter.CopyIntensity(s.overrideBloomConvolutionPreFilterMin, s.bloomConvolutionPreFilterMin,
                          post.convolutionBloom.preFilterMin);
    counter.CopyIntensity(s.overrideBloomConvolutionPreFilterMax, s.bloomConvolutionPreFilterMax,
                          post.convolutionBloom.preFilterMax);
    counter.CopyIntensity(s.overrideBloomConvolutionPreFilterMultiplier,
                          s.bloomConvolutionPreFilterMultiplier,
                          post.convolutionBloom.preFilterMultiplier);
    counter.Copy(s.overrideBloomConvolutionBufferScale,
                 math::Clamp(s.bloomConvolutionBufferScale, 0.0f, 1.0f),
                 post.convolutionBloom.bufferScale);
    counter.Copy(s.overrideHistogramLogMin, s.histogramLogMin, post.histogramLogMin);
    counter.Copy(s.overrideHistogramLogMax, s.histogramLogMax, post.histogramLogMax);

    // 지역 노출.
    counter.CopyEnum(s.overrideLocalExposureMethod, s.localExposureMethod,
                     post.localExposureMethod);
    counter.Copy(s.overrideLocalExposureHighlightContrastScale,
                 s.localExposureHighlightContrastScale, post.localExposureHighlightContrastScale);
    counter.Copy(s.overrideLocalExposureShadowContrastScale, s.localExposureShadowContrastScale,
                 post.localExposureShadowContrastScale);
    counter.Copy(s.overrideLocalExposureHighlightThreshold, s.localExposureHighlightThreshold,
                 post.localExposureHighlightThreshold);
    counter.Copy(s.overrideLocalExposureShadowThreshold, s.localExposureShadowThreshold,
                 post.localExposureShadowThreshold);
    counter.Copy(s.overrideLocalExposureDetailStrength, s.localExposureDetailStrength,
                 post.localExposureDetailStrength);
    counter.Copy(s.overrideLocalExposureBlurredLuminanceBlend, s.localExposureBlurredLuminanceBlend,
                 post.localExposureBlurredLuminanceBlend);
    counter.Copy(s.overrideLocalExposureBlurredLuminanceKernelSizePercent,
                 s.localExposureBlurredLuminanceKernelSizePercent,
                 post.localExposureBlurredLuminanceKernelSizePercent);
    counter.Copy(s.overrideLocalExposureHighlightThresholdStrength,
                 s.localExposureHighlightThresholdStrength,
                 post.localExposureHighlightThresholdStrength);
    counter.Copy(s.overrideLocalExposureShadowThresholdStrength,
                 s.localExposureShadowThresholdStrength, post.localExposureShadowThresholdStrength);
    counter.Copy(s.overrideLocalExposureMiddleGreyBias, s.localExposureMiddleGreyBias,
                 post.localExposureMiddleGreyBias);
    counter.Copy(s.overrideLensFlareTint, s.lensFlareTint, post.lens.lensFlareTint);
    counter.CopyIntensity(s.overrideLensFlareBokehSize, s.lensFlareBokehSize,
                          post.lens.lensFlareBokehSize);
    counter.CopyIntensity(s.overrideLensFlareThreshold, s.lensFlareThreshold,
                          post.lens.lensFlareThreshold);
    if (s.overrideLensFlareTints) {
        for (uint32 index = 0; index < render::PostLensSettings::LensFlareCount; ++index) {
            const LinearColor& tint = s.lensFlareTints[index];
            post.lens.lensFlareTints[index] =
                render::LensFlareTint{{tint.r, tint.g, tint.b}, tint.a};
        }

        ++counter.result.applied;
    }

    counter.CopyEnum(s.overrideVignetteType, s.vignetteType, post.lens.vignetteType);
    counter.Copy(s.overrideVignetteCenter, s.vignetteCenter, post.lens.vignetteCenter);
    counter.Copy(s.overrideVignetteColor, s.vignetteColor, post.lens.vignetteColor);
    counter.Copy(s.overrideVignetteSize, s.vignetteSize, post.lens.vignetteSize);
    counter.Copy(s.overrideVignetteSoftness, s.vignetteSoftness, post.lens.vignetteSoftness);
    counter.Copy(s.overrideSharpen, s.sharpen, post.sharpen);
    counter.CopyIntensity(s.overrideFilmGrainIntensityShadows, s.filmGrainIntensityShadows,
                          post.lens.filmGrainIntensityShadows);
    counter.CopyIntensity(s.overrideFilmGrainIntensityMidtones, s.filmGrainIntensityMidtones,
                          post.lens.filmGrainIntensityMidtones);
    counter.CopyIntensity(s.overrideFilmGrainIntensityHighlights, s.filmGrainIntensityHighlights,
                          post.lens.filmGrainIntensityHighlights);
    counter.CopyIntensity(s.overrideFilmGrainShadowsMax, s.filmGrainShadowsMax,
                          post.lens.filmGrainShadowsMax);
    counter.CopyIntensity(s.overrideFilmGrainHighlightsMin, s.filmGrainHighlightsMin,
                          post.lens.filmGrainHighlightsMin);
    counter.CopyIntensity(s.overrideFilmGrainHighlightsMax, s.filmGrainHighlightsMax,
                          post.lens.filmGrainHighlightsMax);
    counter.CopyPositive(s.overrideFilmGrainScale, s.filmGrainScale, post.lens.filmGrainScale);
    counter.Copy(s.overrideAmbientOcclusionRadiusInWorldSpace, s.ambientOcclusionRadiusInWorldSpace,
                 post.ambientOcclusionRadiusInWorldSpace);
    counter.Copy(s.overrideAmbientOcclusionFadeDistance, s.ambientOcclusionFadeDistance,
                 post.ambientOcclusionFadeDistance);
    counter.Copy(s.overrideAmbientOcclusionFadeRadius, s.ambientOcclusionFadeRadius,
                 post.ambientOcclusionFadeRadius);
    counter.Copy(s.overrideAmbientOcclusionPower, s.ambientOcclusionPower,
                 post.ambientOcclusionPower);
    counter.Copy(s.overrideAmbientOcclusionBias, s.ambientOcclusionBias, post.ambientOcclusionBias);
    counter.Copy(s.overrideAmbientOcclusionQuality, s.ambientOcclusionQuality,
                 post.ambientOcclusionQuality);
    counter.Copy(s.overrideAmbientOcclusionMipBlend, s.ambientOcclusionMipBlend,
                 post.ambientOcclusionMipBlend);
    counter.Copy(s.overrideAmbientOcclusionMipScale, s.ambientOcclusionMipScale,
                 post.ambientOcclusionMipScale);
    counter.Copy(s.overrideAmbientOcclusionMipThreshold, s.ambientOcclusionMipThreshold,
                 post.ambientOcclusionMipThreshold);
    counter.Copy(s.overrideAmbientOcclusionTemporalBlendWeight,
                 s.ambientOcclusionTemporalBlendWeight, post.ambientOcclusionTemporalBlendWeight);

    // 간접광·반사·path tracing.
    counter.CopyEnum(s.overrideDynamicGlobalIlluminationMethod, s.dynamicGlobalIlluminationMethod,
                     post.dynamicGlobalIlluminationMethod);
    counter.Copy(s.overrideIndirectLightingColor, s.indirectLightingColor,
                 post.indirectLightingColor);
    counter.Copy(s.overrideIndirectLightingIntensity, s.indirectLightingIntensity,
                 post.indirectLightingIntensity);
    counter.CopyEnum(s.overrideRadiaRayLightingMode, s.radiaRayLightingMode,
                     post.radia.rayLighting);
    counter.Copy(s.overrideRadiaSceneLightingQuality, s.radiaSceneLightingQuality,
                 post.radia.sceneLightingQuality);
    counter.Copy(s.overrideRadiaSceneDetail, s.radiaSceneDetail, post.radia.sceneDetail);
    counter.Copy(s.overrideRadiaSceneViewDistance, s.radiaSceneViewDistance,
                 post.radia.sceneViewDistance);
    counter.Copy(s.overrideRadiaSceneLightingUpdateSpeed, s.radiaSceneLightingUpdateSpeed,
                 post.radia.sceneLightingUpdateSpeed);
    counter.Copy(s.overrideRadiaFinalGatherQuality, s.radiaFinalGatherQuality,
                 post.radia.finalGatherQuality);
    counter.Copy(s.overrideRadiaFinalGatherLightingUpdateSpeed,
                 s.radiaFinalGatherLightingUpdateSpeed, post.radia.finalGatherLightingUpdateSpeed);
    counter.Copy(s.overrideRadiaFinalGatherScreenTraces, s.radiaFinalGatherScreenTraces,
                 post.radia.finalGatherScreenTraces);
    counter.Copy(s.overrideRadiaMaxTraceDistance, s.radiaMaxTraceDistance,
                 post.radia.maxTraceDistance);
    counter.Copy(s.overrideRadiaSurfaceCacheResolution, s.radiaSurfaceCacheResolution,
                 post.radia.surfaceCacheResolution);
    counter.Copy(s.overrideRadiaDiffuseColorBoost, s.radiaDiffuseColorBoost,
                 post.radia.diffuseColorBoost);
    counter.Copy(s.overrideRadiaSkylightLeaking, s.radiaSkylightLeaking,
                 post.radia.skylightLeaking);
    counter.Copy(s.overrideRadiaSkylightLeakingTint, s.radiaSkylightLeakingTint,
                 post.radia.skylightLeakingTint);
    counter.Copy(s.overrideRadiaFullSkylightLeakingDistance, s.radiaFullSkylightLeakingDistance,
                 post.radia.fullSkylightLeakingDistance);
    counter.Copy(s.overrideRadiaAmbientOcclusionIntensity, s.radiaAmbientOcclusionIntensity,
                 post.radia.ambientOcclusionIntensity);
    counter.CopyEnum(s.overrideReflectionMethod, s.reflectionMethod, post.reflectionMethod);
    counter.Copy(s.overrideRadiaReflectionQuality, s.radiaReflectionQuality,
                 post.radia.reflectionQuality);
    counter.Copy(s.overrideRadiaReflectionScreenTraces, s.radiaReflectionScreenTraces,
                 post.radia.reflectionScreenTraces);
    counter.Copy(s.overrideRadiaReflectionMaxRoughness, s.radiaReflectionMaxRoughness,
                 post.radia.reflectionMaxRoughness);
    counter.Copy(s.overrideRayTracedGiMaxBounces, static_cast<uint32>(s.rayTracedGiMaxBounces),
                 post.rayTracedGiMaxBounces);
    counter.Copy(s.overrideRadiaReflectionMaxBounces,
                 static_cast<uint32>(s.radiaReflectionMaxBounces), post.radia.reflectionMaxBounces);
    counter.Copy(s.overrideRadiaReflectionFrontLayer, s.radiaReflectionFrontLayer,
                 post.radia.reflectionFrontLayer);
    counter.Copy(s.overrideScreenSpaceReflectionIntensity, s.screenSpaceReflectionIntensity,
                 post.screenSpaceReflectionIntensity);
    counter.Copy(s.overrideScreenSpaceReflectionQuality, s.screenSpaceReflectionQuality,
                 post.screenSpaceReflectionQuality);
    counter.Copy(s.overrideScreenSpaceReflectionMaxRoughness, s.screenSpaceReflectionMaxRoughness,
                 post.screenSpaceReflectionMaxRoughness);
    counter.Copy(s.overridePathTracingMaxBounces, static_cast<uint32>(s.pathTracingMaxBounces),
                 post.pathTracing.maxBounces);
    counter.Copy(s.overridePathTracingSamplesPerPixel,
                 static_cast<uint32>(s.pathTracingSamplesPerPixel),
                 post.pathTracing.samplesPerPixel);
    counter.Copy(s.overridePathTracingMaxPathIntensity, s.pathTracingMaxPathIntensity,
                 post.pathTracing.maxPathIntensity);
    counter.Copy(s.overridePathTracingEnableEmissiveMaterials, s.pathTracingEnableEmissiveMaterials,
                 post.pathTracing.emissiveMaterials);
    counter.Copy(s.overridePathTracingEnableReferenceDepthOfField,
                 s.pathTracingEnableReferenceDepthOfField, post.pathTracing.referenceDepthOfField);
    counter.Copy(s.overridePathTracingEnableReferenceAtmosphere,
                 s.pathTracingEnableReferenceAtmosphere, post.pathTracing.referenceAtmosphere);
    counter.Copy(s.overridePathTracingEnableDenoiser, s.pathTracingEnableDenoiser,
                 post.pathTracing.denoiser);
    render::PostPathTracingParts& parts = post.pathTracing.parts;
    counter.Copy(s.overridePathTracingIncludeEmissive, s.pathTracingIncludeEmissive,
                 parts.emissive);
    counter.Copy(s.overridePathTracingIncludeDiffuse, s.pathTracingIncludeDiffuse, parts.diffuse);
    counter.Copy(s.overridePathTracingIncludeIndirectDiffuse, s.pathTracingIncludeIndirectDiffuse,
                 parts.indirectDiffuse);
    counter.Copy(s.overridePathTracingIncludeSpecular, s.pathTracingIncludeSpecular,
                 parts.specular);
    counter.Copy(s.overridePathTracingIncludeIndirectSpecular, s.pathTracingIncludeIndirectSpecular,
                 parts.indirectSpecular);
    counter.Copy(s.overridePathTracingIncludeVolume, s.pathTracingIncludeVolume, parts.volume);
    counter.Copy(s.overridePathTracingIncludeIndirectVolume, s.pathTracingIncludeIndirectVolume,
                 parts.indirectVolume);

    // 조리개·렌즈 모양과 모바일 DOF.
    counter.Copy(s.overrideDepthOfFieldEnabled, s.depthOfFieldEnabled, post.depthOfField.enabled);
    counter.Copy(s.overrideDepthOfFieldMinFstop, s.depthOfFieldMinFstop,
                 post.depthOfField.minFstop);
    counter.Copy(s.overrideDepthOfFieldBladeCount, s.depthOfFieldBladeCount,
                 post.depthOfField.bladeCount);
    counter.Copy(s.overrideDepthOfFieldSqueezeFactor, s.depthOfFieldSqueezeFactor,
                 post.depthOfField.squeezeFactor);
    counter.Copy(s.overrideDepthOfFieldDepthBlurAmount, s.depthOfFieldDepthBlurAmount,
                 post.depthOfField.depthBlurAmount);
    counter.Copy(s.overrideDepthOfFieldDepthBlurRadius, s.depthOfFieldDepthBlurRadius,
                 post.depthOfField.depthBlurRadius);
    counter.Copy(s.overrideDepthOfFieldUseHairDepth, s.depthOfFieldUseHairDepth,
                 post.depthOfField.useHairDepth);
    counter.Copy(s.overrideDepthOfFieldPetzvalBokeh, s.depthOfFieldPetzvalBokeh,
                 post.depthOfField.petzvalBokeh);
    counter.Copy(s.overrideDepthOfFieldPetzvalBokehFalloff, s.depthOfFieldPetzvalBokehFalloff,
                 post.depthOfField.petzvalBokehFalloff);
    counter.Copy(s.overrideDepthOfFieldPetzvalExclusionBoxExtents,
                 s.depthOfFieldPetzvalExclusionBoxExtents,
                 post.depthOfField.petzvalExclusionBoxExtents);
    counter.Copy(s.overrideDepthOfFieldPetzvalExclusionBoxRadius,
                 s.depthOfFieldPetzvalExclusionBoxRadius,
                 post.depthOfField.petzvalExclusionBoxRadius);
    counter.Copy(s.overrideDepthOfFieldAspectRatioScalar,
                 math::Max(s.depthOfFieldAspectRatioScalar, MinAspectRatioScalar),
                 post.depthOfField.aspectRatioScalar);
    counter.Copy(s.overrideDepthOfFieldBarrelRadius, s.depthOfFieldBarrelRadius,
                 post.depthOfField.barrelRadius);
    counter.Copy(s.overrideDepthOfFieldBarrelLength, s.depthOfFieldBarrelLength,
                 post.depthOfField.barrelLength);
    if (s.overrideDepthOfFieldMatteBoxFlags) {
        for (uint32 index = 0; index < render::PostDepthOfFieldSettings::MaxMatteBoxFlags;
             ++index) {
            const PostProcessMatteBoxFlag& flag = s.depthOfFieldMatteBoxFlags[index];
            post.depthOfField.matteBoxFlags[index] =
                render::PostMatteBoxFlag{flag.pitch, flag.roll, flag.length};
        }

        ++counter.result.applied;
    }

    counter.Copy(s.overrideDepthOfFieldFocalRegion, s.depthOfFieldFocalRegion,
                 post.depthOfField.focalRegion);
    counter.Copy(s.overrideDepthOfFieldNearTransitionRegion, s.depthOfFieldNearTransitionRegion,
                 post.depthOfField.nearTransitionRegion);
    counter.Copy(s.overrideDepthOfFieldFarTransitionRegion, s.depthOfFieldFarTransitionRegion,
                 post.depthOfField.farTransitionRegion);
    counter.Copy(s.overrideDepthOfFieldScale, s.depthOfFieldScale, post.depthOfField.scale);
    counter.Copy(s.overrideDepthOfFieldNearBlurSize, s.depthOfFieldNearBlurSize,
                 post.depthOfField.nearBlurSize);
    counter.Copy(s.overrideDepthOfFieldFarBlurSize, s.depthOfFieldFarBlurSize,
                 post.depthOfField.farBlurSize);
    counter.Copy(s.overrideDepthOfFieldOcclusion, s.depthOfFieldOcclusion,
                 post.depthOfField.occlusion);
    counter.Copy(s.overrideDepthOfFieldSkyFocusDistance, s.depthOfFieldSkyFocusDistance,
                 post.depthOfField.skyFocusDistance);
    counter.Copy(s.overrideDepthOfFieldVignetteSize, s.depthOfFieldVignetteSize,
                 post.depthOfField.vignetteSize);
    counter.Copy(s.overrideMobileHqGaussian, s.mobileHqGaussian,
                 post.depthOfField.mobileHqGaussian);
    return counter.result;
}

Result<uint32> ApplyWorldPostProcess(World& world, Allocator& scratch,
                                     const WorldPostProcessRequest& request,
                                     render::PostSettings& post) noexcept {
    Array<PostProcessLayer> layers(scratch);
    if (auto collected = CollectPostProcessLayers(world, request.viewLocation, layers);
        !collected) {
        return Result<uint32>::Failure(collected.Error());
    }

    const uint32 volumes = static_cast<uint32>(layers.Size());
    if (auto reserved = layers.TryReserve(layers.Size() + request.cameraLayers.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    for (const PostProcessLayer& layer : request.cameraLayers) {
        (void)layers.TryPushBack(layer);
    }

    PostProcessSettings blended;
    if (request.defaults != nullptr) {
        blended = *request.defaults;
    }

    BlendPostProcessLayers(world, layers.View(), blended);
    (void)ApplyPostProcessToView(blended, post);
    if (auto* scene = world.GetSubsystem<RenderSceneSubsystem>()) {
        scene->ApplyPostProcessAssets(layers.View(), post, request.postMaterials);
    }

    return Result<uint32>::Success(volumes);
}

Result<uint32> ApplyWorldPostProcessToView(World& world, Allocator& scratch,
                                           Span<const PostProcessLayer> cameraLayers,
                                           render::ViewDesc& view) noexcept {
    const PostProcessSettings defaults = MakePostProcessDefaults(
        ReadPostProcessDefaultFeatures(), view.exposureSettings.extendLuminanceRange);
    WorldPostProcessRequest request;
    request.viewLocation = view.cameraLocation;
    request.defaults = &defaults;
    request.cameraLayers = cameraLayers;
    request.postMaterials = &view.postMaterials;
    return ApplyWorldPostProcess(world, scratch, request, view.post);
}

} // namespace rocks
