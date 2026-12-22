#pragma once

#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <World/PostProcess/PostProcessTypes.h>

namespace rocks {

// 후처리 설정이다(UE FPostProcessSettings의 1차 묶음 — Docs/Design/EngineRuntime 27.5절, 기본
// Scene.cpp:398). 값마다 override 플래그(UE bOverride_X, 기본 거짓)가 짝이다: 켜진 값만 아래 층을
// 덮는다(PostProcessBlending.h OverridePostProcessSettings). 색 보정 Vec4는 (r, g, b, 휘도)다.
//
// 사용 예:
//   PostProcessSettings settings;
//   settings.overrideBloomIntensity = true;
//   settings.bloomIntensity = 2.0f;
//   (void)postProcess.SetSettings(settings);
ROCKS_STRUCT()
struct PostProcessSettings {
    ROCKS_GENERATED_BODY()

    // 흰색 균형.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideTemperatureType = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Temperature",
                   EnableIf = "overrideTemperatureType", DisplayName = "Temperature Type")
    TemperatureMethod temperatureType = TemperatureMethod::WhiteBalance;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideWhiteTemp = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Temperature", EnableIf = "overrideWhiteTemp",
                   SliderMin = 1500, SliderMax = 15000, DisplayName = "Temp")
    float whiteTemp = 6500.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideWhiteTint = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Temperature", EnableIf = "overrideWhiteTint",
                   SliderMin = -1, SliderMax = 1, DisplayName = "Tint")
    float whiteTint = 0.0f;
    // 색 보정 전역.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideColorSaturation = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Global", EnableIf = "overrideColorSaturation",
                   SliderMin = 0, SliderMax = 2, Step = 0.01, DisplayName = "Saturation")
    Vec4d colorSaturation = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideColorContrast = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Global", EnableIf = "overrideColorContrast",
                   SliderMin = 0, SliderMax = 2, Step = 0.01, DisplayName = "Contrast")
    Vec4d colorContrast = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideColorGamma = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Global", EnableIf = "overrideColorGamma",
                   SliderMin = 0, SliderMax = 2, Step = 0.01, DisplayName = "Gamma")
    Vec4d colorGamma = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideColorGain = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Global", EnableIf = "overrideColorGain",
                   SliderMin = 0, SliderMax = 2, Step = 0.01, DisplayName = "Gain")
    Vec4d colorGain = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideColorOffset = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Global", EnableIf = "overrideColorOffset",
                   SliderMin = -1, SliderMax = 1, Step = 0.001, DisplayName = "Offset")
    Vec4d colorOffset = Vec4d(0.0, 0.0, 0.0, 0.0);
    // 톤 매핑.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideTonemappingMethod = false;
    ROCKS_PROPERTY(Edit, Category = "Film", EnableIf = "overrideTonemappingMethod",
                   DisplayName = "Method")
    TonemappingMethod tonemappingMethod = TonemappingMethod::Filmic;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideFilmSlope = false;
    ROCKS_PROPERTY(Edit, Category = "Film", EnableIf = "overrideFilmSlope", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Slope")
    float filmSlope = 0.88f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideFilmToe = false;
    ROCKS_PROPERTY(Edit, Category = "Film", EnableIf = "overrideFilmToe", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Toe")
    float filmToe = 0.55f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideFilmShoulder = false;
    ROCKS_PROPERTY(Edit, Category = "Film", EnableIf = "overrideFilmShoulder", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Shoulder")
    float filmShoulder = 0.26f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideFilmBlackClip = false;
    ROCKS_PROPERTY(Edit, Category = "Film", EnableIf = "overrideFilmBlackClip", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Black clip")
    float filmBlackClip = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideFilmWhiteClip = false;
    ROCKS_PROPERTY(Edit, Category = "Film", EnableIf = "overrideFilmWhiteClip", SliderMin = 0,
                   SliderMax = 1, DisplayName = "White clip")
    float filmWhiteClip = 0.04f;
    // 색 수차·bloom.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideSceneFringeIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Chromatic Aberration",
                   EnableIf = "overrideSceneFringeIntensity", SliderMin = 0, SliderMax = 5,
                   DisplayName = "Intensity")
    float sceneFringeIntensity = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloomMethod = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom", EnableIf = "overrideBloomMethod",
                   DisplayName = "Preferred Method")
    BloomMethod bloomMethod = BloomMethod::Standard;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloomIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom", EnableIf = "overrideBloomIntensity", Min = 0,
                   SliderMax = 8, DisplayName = "Intensity")
    float bloomIntensity = 0.675f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloomThreshold = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloomThreshold",
                   Min = -1, SliderMax = 8, DisplayName = "Threshold",
                   Help = "Brightness where bloom starts. -1 lets every pixel bloom equally.")
    float bloomThreshold = -1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloomSizeScale = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloomSizeScale",
                   Advanced, Min = 0, SliderMax = 64, DisplayName = "Size scale")
    float bloomSizeScale = 4.0f;
    // 노출. 밝기는 EV100이다(UE5 기본 확장 범위 — Scene.cpp:500, UE4 범위 0.03·8은 레거시라 넣지
    // 않는다).
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureMethod = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureMethod",
                   DisplayName = "Metering Mode")
    AutoExposureMethod autoExposureMethod = AutoExposureMethod::Histogram;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureBias = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureBias",
                   SliderMin = -15, SliderMax = 15, DisplayName = "Exposure Compensation",
                   Help = "Exposure offset in stops.")
    float autoExposureBias = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureMinBrightness = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureMinBrightness",
                   Min = -10, SliderMax = 20, DisplayName = "Min Brightness",
                   Help = "Lowest scene brightness adapted to, in EV100.")
    float autoExposureMinBrightness = -10.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureMaxBrightness = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureMaxBrightness",
                   Min = -10, SliderMax = 20, DisplayName = "Max Brightness",
                   Help = "Highest scene brightness adapted to, in EV100.")
    float autoExposureMaxBrightness = 20.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureSpeedUp = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureSpeedUp",
                   Min = 0.02, SliderMax = 20, DisplayName = "Speed Up",
                   Help = "Adaptation speed toward brighter scenes, in stops per second.")
    float autoExposureSpeedUp = 3.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureSpeedDown = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureSpeedDown",
                   Min = 0.02, SliderMax = 20, DisplayName = "Speed Down",
                   Help = "Adaptation speed toward darker scenes, in stops per second.")
    float autoExposureSpeedDown = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureLowPercent = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureLowPercent",
                   Advanced, Min = 0, Max = 100, DisplayName = "Low Percent",
                   Help = "Histogram share of dark pixels ignored when metering.")
    float autoExposureLowPercent = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureHighPercent = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureHighPercent",
                   Advanced, Min = 0, Max = 100, DisplayName = "High Percent",
                   Help = "Histogram share up to which pixels count when metering.")
    float autoExposureHighPercent = 90.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureApplyPhysicalCameraExposure = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure",
                   EnableIf = "overrideAutoExposureApplyPhysicalCameraExposure",
                   DisplayName = "Apply Physical Camera Exposure",
                   Help = "Only affects the manual metering mode.")
    bool autoExposureApplyPhysicalCameraExposure = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideCameraShutterSpeed = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Camera", EnableIf = "overrideCameraShutterSpeed",
                   Min = 0.01, Max = 8000, DisplayName = "Shutter Speed (1/s)")
    float cameraShutterSpeed = 60.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideCameraIso = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Camera", EnableIf = "overrideCameraIso", Min = 1,
                   DisplayName = "ISO", Help = "Sensitivity of the camera sensor.")
    float cameraIso = 100.0f;
    // 렌즈·vignette·grain.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLensFlareIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Lens Flares", EnableIf = "overrideLensFlareIntensity",
                   SliderMin = 0, SliderMax = 16, DisplayName = "Intensity")
    float lensFlareIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideVignetteIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteIntensity",
                   SliderMin = 0, SliderMax = 1)
    float vignetteIntensity = 0.4f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainIntensity",
                   SliderMin = 0, SliderMax = 1)
    float filmGrainIntensity = 0.0f;
    // AO.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionIntensity", Min = 0, Max = 1,
                   DisplayName = "Intensity")
    float ambientOcclusionIntensity = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionRadius = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionRadius", Min = 0.1, SliderMax = 500,
                   DisplayName = "Radius")
    float ambientOcclusionRadius = 200.0f;
    // DOF(초점 거리 0 = 끔 — UE "의도적으로 무효").
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldFocalDistance = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldFocalDistance", Min = 0, SliderMin = 1,
                   SliderMax = 10000, Units = "Centimeters", DisplayName = "Focal Distance",
                   Help = "Distance in focus. Zero turns depth of field off.")
    float depthOfFieldFocalDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldFstop = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Camera", EnableIf = "overrideDepthOfFieldFstop", Min = 1,
                   Max = 32, DisplayName = "Aperture (F-stop)")
    float depthOfFieldFstop = 4.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldSensorWidth = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldSensorWidth", Min = 0.1, SliderMin = 0.1,
                   SliderMax = 1000, Units = "Millimeters", FixedUnits,
                   DisplayName = "Sensor Width (mm)")
    float depthOfFieldSensorWidth = 24.576f;
    // motion blur.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideMotionBlurAmount = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Motion Blur",
                   EnableIf = "overrideMotionBlurAmount", Min = 0, Max = 1, DisplayName = "Amount")
    float motionBlurAmount = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideMotionBlurMax = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Motion Blur",
                   EnableIf = "overrideMotionBlurMax", Min = 0, Max = 100, DisplayName = "Max")
    float motionBlurMax = 5.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideMotionBlurTargetFps = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Motion Blur",
                   EnableIf = "overrideMotionBlurTargetFps", Min = 0, Max = 120,
                   DisplayName = "Target FPS")
    int32 motionBlurTargetFps = 30;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideMotionBlurPerObjectSize = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Motion Blur",
                   EnableIf = "overrideMotionBlurPerObjectSize", Min = 0, SliderMax = 100,
                   DisplayName = "Per Object Size")
    float motionBlurPerObjectSize = 0.0f;

    friend bool operator==(const PostProcessSettings&,
                           const PostProcessSettings&) noexcept = default;
};

// UE ClampMin·ClampMax 범위 안인지다(27.5절 — 비유한 값·범위 밖 enum은 거짓).
ROCKS_WORLD_API bool IsValidPostProcessSettings(const PostProcessSettings& settings) noexcept;

// 범위를 벗어난 유한 값을 가까운 끝으로 옮긴다(편집한 값에 쓴다 — UE PostEditChangeProperty·
// ClampMin·ClampMax). 비유한 값과 enum은 그대로 둔다.
ROCKS_WORLD_API void ClampPostProcessSettings(PostProcessSettings& settings) noexcept;

} // namespace rocks
