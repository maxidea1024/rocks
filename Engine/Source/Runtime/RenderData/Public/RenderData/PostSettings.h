#pragma once

#include <Base/Types.h>

// view 하나의 후처리 설정이다(Docs/Design/Renderer 29.2절 RS6a). 기본값은 UE 5.8
// FPostProcessSettings 생성자(Engine/Private/Scene.cpp)와 UE 템플릿의 확장 휘도 범위
// (r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange 참 — 노출 밝기는 EV100)다. 호스트가
// ViewDesc::post로 넘기고 렌더러 PostChain이 노출·tone map에 쓴다.
//
// 사용 예(수동 노출 — 물리 카메라 f/8, 1/125초, ISO 200):
//   render::PostSettings post;
//   post.exposureMethod = render::AutoExposureMethod::Manual;
//   post.cameraFstop = 8.0f;
//   post.cameraShutterSpeed = 125.0f;
//   post.cameraIso = 200.0f;
//   desc.post = post;
namespace rocks::render {

// 노출 방식이다(UE EAutoExposureMethod — AEM_Basic은 후속).
enum class AutoExposureMethod : uint8 {
    // 휘도 histogram의 외곽값을 뺀 평균에 맞춘다(UE AEM_Histogram).
    Histogram = 0,
    // 물리 카메라 EV100(또는 EV100 0)으로 고정한다(UE AEM_Manual).
    Manual = 1
};

struct PostSettings {
    // UE r.DefaultFeature.AutoExposure.Bias 기본값이다.
    static constexpr float DefaultExposureBias = 1.0f;
    // 확장 휘도 범위의 노출 밝기 범위(EV100)다.
    static constexpr float DefaultExposureMinEv100 = -10.0f;
    static constexpr float DefaultExposureMaxEv100 = 20.0f;
    static constexpr float DefaultExposureLowPercent = 10.0f;
    static constexpr float DefaultExposureHighPercent = 90.0f;
    // 적응 속도(f-stop/초)다.
    static constexpr float DefaultExposureSpeedUp = 3.0f;
    static constexpr float DefaultExposureSpeedDown = 1.0f;
    // histogram 범위(EV100)다.
    static constexpr float DefaultHistogramLogMin = -10.0f;
    static constexpr float DefaultHistogramLogMax = 20.0f;
    static constexpr float DefaultCameraFstop = 4.0f;
    static constexpr float DefaultCameraShutterSpeed = 60.0f;
    static constexpr float DefaultCameraIso = 100.0f;
    static constexpr float DefaultFilmSlope = 0.88f;
    static constexpr float DefaultFilmToe = 0.55f;
    static constexpr float DefaultFilmShoulder = 0.26f;
    static constexpr float DefaultFilmBlackClip = 0.0f;
    static constexpr float DefaultFilmWhiteClip = 0.04f;
    static constexpr float DefaultBlueCorrection = 0.6f;
    static constexpr float DefaultExpandGamut = 1.0f;
    static constexpr float DefaultToneCurveAmount = 1.0f;
    static constexpr float DefaultVignetteIntensity = 0.4f;

    AutoExposureMethod exposureMethod = AutoExposureMethod::Histogram;
    // 노출 보정(f-stop — 2^bias를 곱한다, UE AutoExposureBias)이다.
    float exposureBias = DefaultExposureBias;
    // 자동 노출이 맞출 수 있는 장면 밝기 범위(EV100, UE AutoExposureMinBrightness·MaxBrightness)다.
    float exposureMinEv100 = DefaultExposureMinEv100;
    float exposureMaxEv100 = DefaultExposureMaxEv100;
    // 평균에서 뺄 어두운·밝은 쪽 백분율(UE AutoExposureLowPercent·HighPercent, [1, 99]로 자른다)이다.
    float exposureLowPercent = DefaultExposureLowPercent;
    float exposureHighPercent = DefaultExposureHighPercent;
    // 밝아짐·어두워짐 적응 속도(UE AutoExposureSpeedUp·SpeedDown)다.
    float exposureSpeedUp = DefaultExposureSpeedUp;
    float exposureSpeedDown = DefaultExposureSpeedDown;
    // histogram 범위(EV100, UE HistogramLogMin·HistogramLogMax)다.
    float histogramLogMin = DefaultHistogramLogMin;
    float histogramLogMax = DefaultHistogramLogMax;
    // 수동 노출의 물리 카메라다(UE DepthOfFieldFstop·CameraShutterSpeed(1/초)·CameraISO·
    // AutoExposureApplyPhysicalCameraExposure). 끄면 EV100 0이다.
    float cameraFstop = DefaultCameraFstop;
    float cameraShutterSpeed = DefaultCameraShutterSpeed;
    float cameraIso = DefaultCameraIso;
    bool applyPhysicalCameraExposure = true;
    // filmic 곡선(UE Film*·BlueCorrection·ExpandGamut·ToneCurveAmount)이다.
    float filmSlope = DefaultFilmSlope;
    float filmToe = DefaultFilmToe;
    float filmShoulder = DefaultFilmShoulder;
    float filmBlackClip = DefaultFilmBlackClip;
    float filmWhiteClip = DefaultFilmWhiteClip;
    float blueCorrection = DefaultBlueCorrection;
    float expandGamut = DefaultExpandGamut;
    float toneCurveAmount = DefaultToneCurveAmount;
    // 화면 가장자리 어둡게(UE VignetteIntensity — cos⁴ 법칙, 0이면 끔)다.
    float vignetteIntensity = DefaultVignetteIntensity;
};

} // namespace rocks::render
