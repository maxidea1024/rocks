#include <WorldIntegration/Rendering/PostProcessView.h>

#include <Core/Math/MathUtility.h>

// World 후처리 값 → 장면 view 후처리 변환이다(Docs/Design/EngineRuntime 28.4.1절).
namespace rocks {

namespace {

// 옮김·대응 없음을 세는 도우미다. 대응 없는 첫 필드 이름만 남긴다.
struct PostProcessViewCounter {
    PostProcessViewApply result;

    template <class T>
    void Copy(bool overridden, const T& from, T& to) noexcept {
        if (overridden) {
            to = from;
            ++result.applied;
        }
    }

    // World는 음수 세기도 받지만 렌더러는 거부한다. 음수는 끔이다.
    void CopyIntensity(bool overridden, float from, float& to) noexcept {
        Copy(overridden, math::Max(from, 0.0f), to);
    }

    void Unsupported(bool overridden, const char* name) noexcept {
        if (!overridden) {
            return;
        }

        if (result.firstUnsupported == nullptr) {
            result.firstUnsupported = name;
        }

        ++result.unsupported;
    }
};

} // namespace

PostProcessViewApply ApplyPostProcessToView(const PostProcessSettings& settings,
                                            render::PostSettings& post) noexcept {
    PostProcessViewCounter counter;
    const PostProcessSettings& s = settings;

    // 렌더러에 아직 없는 색 보정·흰색 균형이다.
    counter.Unsupported(s.overrideTemperatureType, "TemperatureType");
    counter.Unsupported(s.overrideWhiteTemp, "WhiteTemp");
    counter.Unsupported(s.overrideWhiteTint, "WhiteTint");
    counter.Unsupported(s.overrideColorSaturation, "ColorSaturation");
    counter.Unsupported(s.overrideColorContrast, "ColorContrast");
    counter.Unsupported(s.overrideColorGamma, "ColorGamma");
    counter.Unsupported(s.overrideColorGain, "ColorGain");
    counter.Unsupported(s.overrideColorOffset, "ColorOffset");

    // 톤 매핑은 렌더러가 filmic뿐이다 — Filmic override는 같은 방식이라 옮긴 것으로 센다.
    if (s.overrideTonemappingMethod) {
        if (s.tonemappingMethod == TonemappingMethod::Filmic) {
            ++counter.result.applied;
        } else {
            counter.Unsupported(true, "TonemappingMethod");
        }
    }

    counter.Copy(s.overrideFilmSlope, s.filmSlope, post.filmSlope);
    counter.Copy(s.overrideFilmToe, s.filmToe, post.filmToe);
    counter.Copy(s.overrideFilmShoulder, s.filmShoulder, post.filmShoulder);
    counter.Copy(s.overrideFilmBlackClip, s.filmBlackClip, post.filmBlackClip);
    counter.Copy(s.overrideFilmWhiteClip, s.filmWhiteClip, post.filmWhiteClip);
    counter.CopyIntensity(s.overrideSceneFringeIntensity, s.sceneFringeIntensity,
                          post.lens.fringeIntensity);

    // bloom은 렌더러가 Standard(UE BM_SOG)뿐이다.
    if (s.overrideBloomMethod) {
        if (s.bloomMethod == BloomMethod::Standard) {
            ++counter.result.applied;
        } else {
            counter.Unsupported(true, "BloomMethod");
        }
    }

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
    return counter.result;
}

} // namespace rocks
