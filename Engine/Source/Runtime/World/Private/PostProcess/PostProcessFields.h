#pragma once

#include <Base/NumericLimits.h>
#include <World/PostProcess/PostProcessSettings.h>

// 후처리 설정 필드의 표 하나다(Docs/Design/Renderer 51.9.2절). 섞기·표지 합치기·범위 검사가 이
// 표를 같이 쓴다.
namespace rocks {

// 받아들이는 값의 범위(양 끝 포함)다. 기본은 유한한 값 전부다(UE ClampMin·ClampMax가 있는 값만
// 좁힌다).
struct PostProcessRange {
    float minimum = -NumericLimits<float>::Max();
    float maximum = NumericLimits<float>::Max();
};

// 필드마다 visitor의 함수 하나를 부른다. 인자는 표지와 값의 멤버 포인터다.
// - Lerp: 가중치로 섞는 실수·벡터·색(과 그 배열)이다(UE LERP_PP).
// - FocalDistance: 0이 "끔"인 초점 거리다.
// - Set·SetNumber·Integer·Enum: 섞지 않고 바꾸는 값이다(UE SET_PP).
template <class Visitor>
void VisitPostProcessFields(Visitor& visitor) noexcept {
    using Settings = PostProcessSettings;
    visitor.Enum(&Settings::overrideTemperatureType, &Settings::temperatureType,
                 TemperatureMethod::ColorTemperature);
    visitor.Lerp(&Settings::overrideWhiteTemp, &Settings::whiteTemp);
    visitor.Lerp(&Settings::overrideWhiteTint, &Settings::whiteTint);
    visitor.Lerp(&Settings::overrideColorSaturation, &Settings::colorSaturation);
    visitor.Lerp(&Settings::overrideColorContrast, &Settings::colorContrast);
    visitor.Lerp(&Settings::overrideColorGamma, &Settings::colorGamma);
    visitor.Lerp(&Settings::overrideColorGain, &Settings::colorGain);
    visitor.Lerp(&Settings::overrideColorOffset, &Settings::colorOffset);
    visitor.Lerp(&Settings::overrideColorSaturationShadows, &Settings::colorSaturationShadows);
    visitor.Lerp(&Settings::overrideColorContrastShadows, &Settings::colorContrastShadows);
    visitor.Lerp(&Settings::overrideColorGammaShadows, &Settings::colorGammaShadows);
    visitor.Lerp(&Settings::overrideColorGainShadows, &Settings::colorGainShadows);
    visitor.Lerp(&Settings::overrideColorOffsetShadows, &Settings::colorOffsetShadows);
    visitor.Lerp(&Settings::overrideColorSaturationMidtones, &Settings::colorSaturationMidtones);
    visitor.Lerp(&Settings::overrideColorContrastMidtones, &Settings::colorContrastMidtones);
    visitor.Lerp(&Settings::overrideColorGammaMidtones, &Settings::colorGammaMidtones);
    visitor.Lerp(&Settings::overrideColorGainMidtones, &Settings::colorGainMidtones);
    visitor.Lerp(&Settings::overrideColorOffsetMidtones, &Settings::colorOffsetMidtones);
    visitor.Lerp(&Settings::overrideColorSaturationHighlights,
                 &Settings::colorSaturationHighlights);
    visitor.Lerp(&Settings::overrideColorContrastHighlights, &Settings::colorContrastHighlights);
    visitor.Lerp(&Settings::overrideColorGammaHighlights, &Settings::colorGammaHighlights);
    visitor.Lerp(&Settings::overrideColorGainHighlights, &Settings::colorGainHighlights);
    visitor.Lerp(&Settings::overrideColorOffsetHighlights, &Settings::colorOffsetHighlights);
    visitor.Lerp(&Settings::overrideColorCorrectionShadowsMax,
                 &Settings::colorCorrectionShadowsMax);
    visitor.Lerp(&Settings::overrideColorCorrectionHighlightsMin,
                 &Settings::colorCorrectionHighlightsMin);
    visitor.Lerp(&Settings::overrideColorCorrectionHighlightsMax,
                 &Settings::colorCorrectionHighlightsMax);
    visitor.Lerp(&Settings::overrideBlueCorrection, &Settings::blueCorrection,
                 PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideExpandGamut, &Settings::expandGamut, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideToneCurveAmount, &Settings::toneCurveAmount,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideSceneColorTint, &Settings::sceneColorTint);
    visitor.Enum(&Settings::overrideTonemappingMethod, &Settings::tonemappingMethod,
                 TonemappingMethod::StandardAces);
    visitor.Lerp(&Settings::overrideFilmSlope, &Settings::filmSlope);
    visitor.Lerp(&Settings::overrideFilmToe, &Settings::filmToe);
    visitor.Lerp(&Settings::overrideFilmShoulder, &Settings::filmShoulder);
    visitor.Lerp(&Settings::overrideFilmBlackClip, &Settings::filmBlackClip);
    visitor.Lerp(&Settings::overrideFilmWhiteClip, &Settings::filmWhiteClip);
    visitor.Lerp(&Settings::overrideSceneFringeIntensity, &Settings::sceneFringeIntensity);
    visitor.Lerp(&Settings::overrideChromaticAberrationStartOffset,
                 &Settings::chromaticAberrationStartOffset);
    visitor.Enum(&Settings::overrideBloomMethod, &Settings::bloomMethod, BloomMethod::Convolution);
    visitor.Lerp(&Settings::overrideBloomIntensity, &Settings::bloomIntensity,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloomThreshold, &Settings::bloomThreshold,
                 PostProcessRange{-1.0f});
    visitor.Lerp(&Settings::overrideBloomSizeScale, &Settings::bloomSizeScale,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloomGaussianIntensity, &Settings::bloomGaussianIntensity,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloom1Size, &Settings::bloom1Size, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloom1Tint, &Settings::bloom1Tint);
    visitor.Lerp(&Settings::overrideBloom2Size, &Settings::bloom2Size, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloom2Tint, &Settings::bloom2Tint);
    visitor.Lerp(&Settings::overrideBloom3Size, &Settings::bloom3Size, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloom3Tint, &Settings::bloom3Tint);
    visitor.Lerp(&Settings::overrideBloom4Size, &Settings::bloom4Size, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloom4Tint, &Settings::bloom4Tint);
    visitor.Lerp(&Settings::overrideBloom5Size, &Settings::bloom5Size, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloom5Tint, &Settings::bloom5Tint);
    visitor.Lerp(&Settings::overrideBloom6Size, &Settings::bloom6Size, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloom6Tint, &Settings::bloom6Tint);
    visitor.Lerp(&Settings::overrideBloomConvolutionIntensity, &Settings::bloomConvolutionIntensity,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloomConvolutionScatterDispersion,
                 &Settings::bloomConvolutionScatterDispersion, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloomConvolutionSize, &Settings::bloomConvolutionSize,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideBloomConvolutionPreFilterMin,
                 &Settings::bloomConvolutionPreFilterMin);
    visitor.Lerp(&Settings::overrideBloomConvolutionPreFilterMax,
                 &Settings::bloomConvolutionPreFilterMax);
    visitor.Lerp(&Settings::overrideBloomConvolutionPreFilterMultiplier,
                 &Settings::bloomConvolutionPreFilterMultiplier);
    visitor.SetNumber(&Settings::overrideBloomConvolutionBufferScale,
                      &Settings::bloomConvolutionBufferScale, PostProcessRange{0.0f});
    visitor.Enum(&Settings::overrideAutoExposureMethod, &Settings::autoExposureMethod,
                 AutoExposureMethod::Manual);
    visitor.Lerp(&Settings::overrideAutoExposureBias, &Settings::autoExposureBias);
    visitor.Lerp(&Settings::overrideAutoExposureMinBrightness, &Settings::autoExposureMinBrightness,
                 PostProcessRange{-10.0f});
    visitor.Lerp(&Settings::overrideAutoExposureMaxBrightness, &Settings::autoExposureMaxBrightness,
                 PostProcessRange{-10.0f});
    visitor.Lerp(&Settings::overrideAutoExposureSpeedUp, &Settings::autoExposureSpeedUp,
                 PostProcessRange{0.02f});
    visitor.Lerp(&Settings::overrideAutoExposureSpeedDown, &Settings::autoExposureSpeedDown,
                 PostProcessRange{0.02f});
    visitor.Lerp(&Settings::overrideAutoExposureLowPercent, &Settings::autoExposureLowPercent,
                 PostProcessRange{0.0f, 100.0f});
    visitor.Lerp(&Settings::overrideAutoExposureHighPercent, &Settings::autoExposureHighPercent,
                 PostProcessRange{0.0f, 100.0f});
    visitor.Lerp(&Settings::overrideHistogramLogMin, &Settings::histogramLogMin);
    visitor.Lerp(&Settings::overrideHistogramLogMax, &Settings::histogramLogMax);
    visitor.Set(&Settings::overrideAutoExposureApplyPhysicalCameraExposure,
                &Settings::autoExposureApplyPhysicalCameraExposure);
    visitor.Lerp(&Settings::overrideCameraShutterSpeed, &Settings::cameraShutterSpeed,
                 PostProcessRange{0.01f, 8000.0f});
    visitor.Lerp(&Settings::overrideCameraIso, &Settings::cameraIso, PostProcessRange{1.0f});
    visitor.Enum(&Settings::overrideLocalExposureMethod, &Settings::localExposureMethod,
                 LocalExposureMethod::Fusion);
    visitor.Lerp(&Settings::overrideLocalExposureHighlightContrastScale,
                 &Settings::localExposureHighlightContrastScale);
    visitor.Lerp(&Settings::overrideLocalExposureShadowContrastScale,
                 &Settings::localExposureShadowContrastScale);
    visitor.Lerp(&Settings::overrideLocalExposureHighlightThreshold,
                 &Settings::localExposureHighlightThreshold);
    visitor.Lerp(&Settings::overrideLocalExposureShadowThreshold,
                 &Settings::localExposureShadowThreshold);
    visitor.Lerp(&Settings::overrideLocalExposureDetailStrength,
                 &Settings::localExposureDetailStrength);
    visitor.Lerp(&Settings::overrideLocalExposureBlurredLuminanceBlend,
                 &Settings::localExposureBlurredLuminanceBlend);
    visitor.Lerp(&Settings::overrideLocalExposureBlurredLuminanceKernelSizePercent,
                 &Settings::localExposureBlurredLuminanceKernelSizePercent);
    visitor.Lerp(&Settings::overrideLocalExposureHighlightThresholdStrength,
                 &Settings::localExposureHighlightThresholdStrength);
    visitor.Lerp(&Settings::overrideLocalExposureShadowThresholdStrength,
                 &Settings::localExposureShadowThresholdStrength);
    visitor.Lerp(&Settings::overrideLocalExposureMiddleGreyBias,
                 &Settings::localExposureMiddleGreyBias);
    visitor.Lerp(&Settings::overrideLensFlareIntensity, &Settings::lensFlareIntensity);
    visitor.Lerp(&Settings::overrideLensFlareTint, &Settings::lensFlareTint);
    visitor.Lerp(&Settings::overrideLensFlareBokehSize, &Settings::lensFlareBokehSize);
    visitor.Lerp(&Settings::overrideLensFlareThreshold, &Settings::lensFlareThreshold);
    visitor.Lerp(&Settings::overrideLensFlareTints, &Settings::lensFlareTints);
    visitor.Lerp(&Settings::overrideVignetteIntensity, &Settings::vignetteIntensity);
    visitor.Enum(&Settings::overrideVignetteType, &Settings::vignetteType, VignetteType::Oval);
    visitor.Lerp(&Settings::overrideVignetteCenter, &Settings::vignetteCenter);
    visitor.Lerp(&Settings::overrideVignetteColor, &Settings::vignetteColor);
    visitor.Lerp(&Settings::overrideVignetteSize, &Settings::vignetteSize, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideVignetteSoftness, &Settings::vignetteSoftness,
                 PostProcessRange{0.001f});
    visitor.Lerp(&Settings::overrideSharpen, &Settings::sharpen, PostProcessRange{0.0f, 10.0f});
    visitor.Lerp(&Settings::overrideFilmGrainIntensity, &Settings::filmGrainIntensity);
    visitor.Lerp(&Settings::overrideFilmGrainIntensityShadows,
                 &Settings::filmGrainIntensityShadows);
    visitor.Lerp(&Settings::overrideFilmGrainIntensityMidtones,
                 &Settings::filmGrainIntensityMidtones);
    visitor.Lerp(&Settings::overrideFilmGrainIntensityHighlights,
                 &Settings::filmGrainIntensityHighlights);
    visitor.Lerp(&Settings::overrideFilmGrainShadowsMax, &Settings::filmGrainShadowsMax);
    visitor.Lerp(&Settings::overrideFilmGrainHighlightsMin, &Settings::filmGrainHighlightsMin);
    visitor.Lerp(&Settings::overrideFilmGrainHighlightsMax, &Settings::filmGrainHighlightsMax);
    visitor.Lerp(&Settings::overrideFilmGrainScale, &Settings::filmGrainScale);
    visitor.Lerp(&Settings::overrideAmbientOcclusionIntensity, &Settings::ambientOcclusionIntensity,
                 PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionStaticFraction,
                 &Settings::ambientOcclusionStaticFraction, PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionRadius, &Settings::ambientOcclusionRadius,
                 PostProcessRange{0.1f});
    visitor.Set(&Settings::overrideAmbientOcclusionRadiusInWorldSpace,
                &Settings::ambientOcclusionRadiusInWorldSpace);
    visitor.Lerp(&Settings::overrideAmbientOcclusionFadeDistance,
                 &Settings::ambientOcclusionFadeDistance, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionFadeRadius,
                 &Settings::ambientOcclusionFadeRadius, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionPower, &Settings::ambientOcclusionPower,
                 PostProcessRange{0.1f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionBias, &Settings::ambientOcclusionBias,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionQuality, &Settings::ambientOcclusionQuality,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionMipBlend, &Settings::ambientOcclusionMipBlend,
                 PostProcessRange{0.1f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionMipScale, &Settings::ambientOcclusionMipScale,
                 PostProcessRange{0.5f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionMipThreshold,
                 &Settings::ambientOcclusionMipThreshold, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideAmbientOcclusionTemporalBlendWeight,
                 &Settings::ambientOcclusionTemporalBlendWeight, PostProcessRange{0.0f});
    visitor.Enum(&Settings::overrideDynamicGlobalIlluminationMethod,
                 &Settings::dynamicGlobalIlluminationMethod,
                 DynamicGlobalIlluminationMethod::RayTraced);
    visitor.Lerp(&Settings::overrideIndirectLightingColor, &Settings::indirectLightingColor);
    visitor.Lerp(&Settings::overrideIndirectLightingIntensity, &Settings::indirectLightingIntensity,
                 PostProcessRange{0.0f});
    visitor.Integer(&Settings::overrideRayTracedGiMaxBounces, &Settings::rayTracedGiMaxBounces, 1,
                    8);
    visitor.Enum(&Settings::overrideRadiaRayLightingMode, &Settings::radiaRayLightingMode,
                 RadiaRayLightingMode::HitLighting);
    visitor.SetNumber(&Settings::overrideRadiaSceneLightingQuality,
                      &Settings::radiaSceneLightingQuality, PostProcessRange{0.25f});
    visitor.SetNumber(&Settings::overrideRadiaSceneDetail, &Settings::radiaSceneDetail,
                      PostProcessRange{0.25f});
    visitor.SetNumber(&Settings::overrideRadiaSceneViewDistance, &Settings::radiaSceneViewDistance,
                      PostProcessRange{1.0f});
    visitor.SetNumber(&Settings::overrideRadiaSceneLightingUpdateSpeed,
                      &Settings::radiaSceneLightingUpdateSpeed, PostProcessRange{0.5f});
    visitor.SetNumber(&Settings::overrideRadiaFinalGatherQuality,
                      &Settings::radiaFinalGatherQuality, PostProcessRange{0.25f});
    visitor.SetNumber(&Settings::overrideRadiaFinalGatherLightingUpdateSpeed,
                      &Settings::radiaFinalGatherLightingUpdateSpeed, PostProcessRange{0.5f});
    visitor.Set(&Settings::overrideRadiaFinalGatherScreenTraces,
                &Settings::radiaFinalGatherScreenTraces);
    visitor.SetNumber(&Settings::overrideRadiaMaxTraceDistance, &Settings::radiaMaxTraceDistance,
                      PostProcessRange{1.0f});
    visitor.SetNumber(&Settings::overrideRadiaSurfaceCacheResolution,
                      &Settings::radiaSurfaceCacheResolution, PostProcessRange{0.5f, 1.0f});
    visitor.Lerp(&Settings::overrideRadiaDiffuseColorBoost, &Settings::radiaDiffuseColorBoost,
                 PostProcessRange{1.0f, 4.0f});
    visitor.Lerp(&Settings::overrideRadiaSkylightLeaking, &Settings::radiaSkylightLeaking,
                 PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideRadiaSkylightLeakingTint, &Settings::radiaSkylightLeakingTint);
    visitor.Lerp(&Settings::overrideRadiaFullSkylightLeakingDistance,
                 &Settings::radiaFullSkylightLeakingDistance, PostProcessRange{0.1f});
    visitor.Lerp(&Settings::overrideRadiaAmbientOcclusionIntensity,
                 &Settings::radiaAmbientOcclusionIntensity, PostProcessRange{0.0f, 1.0f});
    visitor.Enum(&Settings::overrideReflectionMethod, &Settings::reflectionMethod,
                 ReflectionMethod::RayTraced);
    visitor.SetNumber(&Settings::overrideRadiaReflectionQuality, &Settings::radiaReflectionQuality,
                      PostProcessRange{0.25f});
    visitor.Set(&Settings::overrideRadiaReflectionScreenTraces,
                &Settings::radiaReflectionScreenTraces);
    visitor.SetNumber(&Settings::overrideRadiaReflectionMaxRoughness,
                      &Settings::radiaReflectionMaxRoughness, PostProcessRange{0.0f, 1.0f});
    visitor.Integer(&Settings::overrideRadiaReflectionMaxBounces,
                    &Settings::radiaReflectionMaxBounces, 1, 8);
    visitor.Set(&Settings::overrideRadiaReflectionFrontLayer, &Settings::radiaReflectionFrontLayer);
    visitor.Lerp(&Settings::overrideScreenSpaceReflectionIntensity,
                 &Settings::screenSpaceReflectionIntensity, PostProcessRange{0.0f, 100.0f});
    visitor.Lerp(&Settings::overrideScreenSpaceReflectionQuality,
                 &Settings::screenSpaceReflectionQuality, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideScreenSpaceReflectionMaxRoughness,
                 &Settings::screenSpaceReflectionMaxRoughness, PostProcessRange{0.01f, 1.0f});
    visitor.Integer(&Settings::overridePathTracingMaxBounces, &Settings::pathTracingMaxBounces, 0,
                    100);
    visitor.Integer(&Settings::overridePathTracingSamplesPerPixel,
                    &Settings::pathTracingSamplesPerPixel, 1, NumericLimits<int32>::Max());
    visitor.Lerp(&Settings::overridePathTracingMaxPathIntensity,
                 &Settings::pathTracingMaxPathIntensity, PostProcessRange{1.0f, 65504.0f});
    visitor.Set(&Settings::overridePathTracingEnableEmissiveMaterials,
                &Settings::pathTracingEnableEmissiveMaterials);
    visitor.Set(&Settings::overridePathTracingEnableReferenceDepthOfField,
                &Settings::pathTracingEnableReferenceDepthOfField);
    visitor.Set(&Settings::overridePathTracingEnableReferenceAtmosphere,
                &Settings::pathTracingEnableReferenceAtmosphere);
    visitor.Set(&Settings::overridePathTracingEnableDenoiser, &Settings::pathTracingEnableDenoiser);
    visitor.Set(&Settings::overridePathTracingIncludeEmissive,
                &Settings::pathTracingIncludeEmissive);
    visitor.Set(&Settings::overridePathTracingIncludeDiffuse, &Settings::pathTracingIncludeDiffuse);
    visitor.Set(&Settings::overridePathTracingIncludeIndirectDiffuse,
                &Settings::pathTracingIncludeIndirectDiffuse);
    visitor.Set(&Settings::overridePathTracingIncludeSpecular,
                &Settings::pathTracingIncludeSpecular);
    visitor.Set(&Settings::overridePathTracingIncludeIndirectSpecular,
                &Settings::pathTracingIncludeIndirectSpecular);
    visitor.Set(&Settings::overridePathTracingIncludeVolume, &Settings::pathTracingIncludeVolume);
    visitor.Set(&Settings::overridePathTracingIncludeIndirectVolume,
                &Settings::pathTracingIncludeIndirectVolume);
    visitor.FocalDistance(&Settings::overrideDepthOfFieldFocalDistance,
                          &Settings::depthOfFieldFocalDistance, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldFstop, &Settings::depthOfFieldFstop,
                 PostProcessRange{1.0f, 32.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldSensorWidth, &Settings::depthOfFieldSensorWidth,
                 PostProcessRange{0.1f});
    visitor.Set(&Settings::overrideDepthOfFieldEnabled, &Settings::depthOfFieldEnabled);
    visitor.Lerp(&Settings::overrideDepthOfFieldMinFstop, &Settings::depthOfFieldMinFstop,
                 PostProcessRange{0.0f, 32.0f});
    visitor.Integer(&Settings::overrideDepthOfFieldBladeCount, &Settings::depthOfFieldBladeCount, 4,
                    16);
    visitor.Lerp(&Settings::overrideDepthOfFieldSqueezeFactor, &Settings::depthOfFieldSqueezeFactor,
                 PostProcessRange{1.0f, 2.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldDepthBlurAmount,
                 &Settings::depthOfFieldDepthBlurAmount, PostProcessRange{0.000001f, 100.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldDepthBlurRadius,
                 &Settings::depthOfFieldDepthBlurRadius, PostProcessRange{0.0f});
    visitor.Set(&Settings::overrideDepthOfFieldUseHairDepth, &Settings::depthOfFieldUseHairDepth);
    visitor.Lerp(&Settings::overrideDepthOfFieldPetzvalBokeh, &Settings::depthOfFieldPetzvalBokeh,
                 PostProcessRange{-10.0f, 10.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldPetzvalBokehFalloff,
                 &Settings::depthOfFieldPetzvalBokehFalloff, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldPetzvalExclusionBoxExtents,
                 &Settings::depthOfFieldPetzvalExclusionBoxExtents, PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldPetzvalExclusionBoxRadius,
                 &Settings::depthOfFieldPetzvalExclusionBoxRadius, PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldAspectRatioScalar,
                 &Settings::depthOfFieldAspectRatioScalar, PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldBarrelRadius, &Settings::depthOfFieldBarrelRadius,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldBarrelLength, &Settings::depthOfFieldBarrelLength,
                 PostProcessRange{0.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldMatteBoxFlags,
                 &Settings::depthOfFieldMatteBoxFlags);
    visitor.Lerp(&Settings::overrideDepthOfFieldFocalRegion, &Settings::depthOfFieldFocalRegion);
    visitor.Lerp(&Settings::overrideDepthOfFieldNearTransitionRegion,
                 &Settings::depthOfFieldNearTransitionRegion);
    visitor.Lerp(&Settings::overrideDepthOfFieldFarTransitionRegion,
                 &Settings::depthOfFieldFarTransitionRegion);
    visitor.Lerp(&Settings::overrideDepthOfFieldScale, &Settings::depthOfFieldScale,
                 PostProcessRange{0.0f, 2.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldNearBlurSize, &Settings::depthOfFieldNearBlurSize);
    visitor.Lerp(&Settings::overrideDepthOfFieldFarBlurSize, &Settings::depthOfFieldFarBlurSize);
    visitor.Lerp(&Settings::overrideDepthOfFieldOcclusion, &Settings::depthOfFieldOcclusion,
                 PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldSkyFocusDistance,
                 &Settings::depthOfFieldSkyFocusDistance, PostProcessRange{0.0f, 200000.0f});
    visitor.Lerp(&Settings::overrideDepthOfFieldVignetteSize, &Settings::depthOfFieldVignetteSize);
    visitor.Set(&Settings::overrideMobileHqGaussian, &Settings::mobileHqGaussian);
    visitor.Lerp(&Settings::overrideMotionBlurAmount, &Settings::motionBlurAmount,
                 PostProcessRange{0.0f, 1.0f});
    visitor.Lerp(&Settings::overrideMotionBlurMax, &Settings::motionBlurMax,
                 PostProcessRange{0.0f, 100.0f});
    visitor.Integer(&Settings::overrideMotionBlurTargetFps, &Settings::motionBlurTargetFps, 0, 120);
    visitor.Lerp(&Settings::overrideMotionBlurPerObjectSize, &Settings::motionBlurPerObjectSize,
                 PostProcessRange{0.0f});
    visitor.Integer(&Settings::overrideUserFlags, &Settings::userFlags, NumericLimits<int32>::Min(),
                    NumericLimits<int32>::Max());
}

} // namespace rocks
