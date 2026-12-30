#include <WorldIntegration/Rendering/PostProcessDefaults.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

#include "PostProcessDefaultSettings.h"

// 후처리 프로젝트 기본값이다(Docs/Design/Renderer 51.9.4절 — UE SceneView.cpp:2050–2110).
namespace rocks {

namespace {

// 자동 노출을 껐을 때의 고정 밝기다(UE — 휘도 1, 최대 휘도 1.2 기준).
constexpr float FixedExposureLuminance = 1.0f;
constexpr float FixedExposureMaxLuminance = 1.2f;

} // namespace

PostProcessDefaultFeatures ReadPostProcessDefaultFeatures() noexcept {
    PostProcessDefaultFeatures features;
    if (config::detail::CurrentBinding().snapshot == nullptr) {
        return features;
    }

    namespace settings = post_process_default_settings;
    features.bloom = settings::BloomVar.Get();
    features.ambientOcclusion = settings::AmbientOcclusionVar.Get();
    features.autoExposure = settings::AutoExposureVar.Get();
    features.autoExposureMethod =
        static_cast<AutoExposureMethod>(settings::AutoExposureMethodVar.Get());
    features.autoExposureBias = settings::AutoExposureBiasVar.Get();
    features.motionBlur = settings::MotionBlurVar.Get();
    features.lensFlare = settings::LensFlareVar.Get();
    features.localExposureHighlightContrast = settings::LocalExposureHighlightContrastVar.Get();
    features.localExposureShadowContrast = settings::LocalExposureShadowContrastVar.Get();
    return features;
}

PostProcessSettings MakePostProcessDefaults(const PostProcessDefaultFeatures& features,
                                            bool extendedLuminanceRange) noexcept {
    const PostProcessDefaultFeatures engine;
    PostProcessSettings out;
    out.overrideBloomIntensity = features.bloom != engine.bloom;
    if (!features.bloom) {
        out.bloomIntensity = 0.0f;
    }

    out.overrideAmbientOcclusionIntensity = features.ambientOcclusion != engine.ambientOcclusion;
    if (!features.ambientOcclusion) {
        out.ambientOcclusionIntensity = 0.0f;
    }

    if (!features.autoExposure) {
        const float brightness =
            extendedLuminanceRange
                ? platform::PlatformMath::Log2(FixedExposureLuminance / FixedExposureMaxLuminance)
                : FixedExposureLuminance;
        out.overrideAutoExposureMinBrightness = true;
        out.overrideAutoExposureMaxBrightness = true;
        out.autoExposureMinBrightness = brightness;
        out.autoExposureMaxBrightness = brightness;
    } else {
        out.overrideAutoExposureMethod = features.autoExposureMethod != engine.autoExposureMethod;
        out.autoExposureMethod = features.autoExposureMethod;
    }

    out.overrideAutoExposureBias = features.autoExposureBias != engine.autoExposureBias;
    out.autoExposureBias = features.autoExposureBias;
    out.overrideMotionBlurAmount = features.motionBlur != engine.motionBlur;
    if (!features.motionBlur) {
        out.motionBlurAmount = 0.0f;
    }

    out.overrideLensFlareIntensity = features.lensFlare != engine.lensFlare;
    if (!features.lensFlare) {
        out.lensFlareIntensity = 0.0f;
    }

    const float highlight = math::Clamp(features.localExposureHighlightContrast, 0.0f, 1.0f);
    const float shadow = math::Clamp(features.localExposureShadowContrast, 0.0f, 1.0f);
    out.overrideLocalExposureHighlightContrastScale =
        highlight != engine.localExposureHighlightContrast;
    out.localExposureHighlightContrastScale = highlight;
    out.overrideLocalExposureShadowContrastScale = shadow != engine.localExposureShadowContrast;
    out.localExposureShadowContrastScale = shadow;
    return out;
}

} // namespace rocks
