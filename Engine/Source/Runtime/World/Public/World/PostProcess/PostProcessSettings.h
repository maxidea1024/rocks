#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <World/PostProcess/PostProcessMatteBoxFlag.h>
#include <World/PostProcess/PostProcessTypes.h>

namespace rocks {

// 후처리 설정이다(UE FPostProcessSettings에서 Rocks에 대응 기능이 있는 숫자·색·방식 값 —
// Docs/Design/EngineRuntime 27.5절, Docs/Design/Renderer 51.9.2절, 기본 Scene.cpp:398). 값마다
// override 플래그(UE bOverride_X, 기본 거짓)가 짝이다: 켜진 값만 아래 층을
// 덮는다(PostProcessBlending.h OverridePostProcessSettings). 색 보정 Vec4는 (r, g, b, 모두에 거는
// 값)이다. 필드를 더하면 Private/PostProcess/PostProcessFields.h의 표와 WorldIntegration의
// ApplyPostProcessToView에도 넣는다(빠지면 시험이 실패한다).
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
    // 어두운·중간·밝은 구간의 색 보정과 구간 경계다. 전체 보정에 곱한다(offset은 더한다).
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorSaturationShadows = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Shadows",
                   EnableIf = "overrideColorSaturationShadows", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Saturation")
    Vec4d colorSaturationShadows = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorContrastShadows = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Shadows",
                   EnableIf = "overrideColorContrastShadows", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Contrast")
    Vec4d colorContrastShadows = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorGammaShadows = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Shadows", EnableIf = "overrideColorGammaShadows",
                   SliderMin = 0, SliderMax = 2, Step = 0.01, DisplayName = "Gamma")
    Vec4d colorGammaShadows = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorGainShadows = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Shadows", EnableIf = "overrideColorGainShadows",
                   SliderMin = 0, SliderMax = 2, Step = 0.01, DisplayName = "Gain")
    Vec4d colorGainShadows = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorOffsetShadows = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Shadows",
                   EnableIf = "overrideColorOffsetShadows", SliderMin = -1, SliderMax = 1,
                   Step = 0.001, DisplayName = "Offset")
    Vec4d colorOffsetShadows = Vec4d(0.0, 0.0, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorSaturationMidtones = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Midtones",
                   EnableIf = "overrideColorSaturationMidtones", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Saturation")
    Vec4d colorSaturationMidtones = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorContrastMidtones = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Midtones",
                   EnableIf = "overrideColorContrastMidtones", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Contrast")
    Vec4d colorContrastMidtones = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorGammaMidtones = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Midtones",
                   EnableIf = "overrideColorGammaMidtones", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Gamma")
    Vec4d colorGammaMidtones = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorGainMidtones = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Midtones",
                   EnableIf = "overrideColorGainMidtones", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Gain")
    Vec4d colorGainMidtones = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorOffsetMidtones = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Midtones",
                   EnableIf = "overrideColorOffsetMidtones", SliderMin = -1, SliderMax = 1,
                   Step = 0.001, DisplayName = "Offset")
    Vec4d colorOffsetMidtones = Vec4d(0.0, 0.0, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorSaturationHighlights = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Highlights",
                   EnableIf = "overrideColorSaturationHighlights", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Saturation")
    Vec4d colorSaturationHighlights = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorContrastHighlights = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Highlights",
                   EnableIf = "overrideColorContrastHighlights", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Contrast")
    Vec4d colorContrastHighlights = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorGammaHighlights = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Highlights",
                   EnableIf = "overrideColorGammaHighlights", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Gamma")
    Vec4d colorGammaHighlights = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorGainHighlights = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Highlights",
                   EnableIf = "overrideColorGainHighlights", SliderMin = 0, SliderMax = 2,
                   Step = 0.01, DisplayName = "Gain")
    Vec4d colorGainHighlights = Vec4d(1.0, 1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorOffsetHighlights = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Highlights",
                   EnableIf = "overrideColorOffsetHighlights", SliderMin = -1, SliderMax = 1,
                   Step = 0.001, DisplayName = "Offset")
    Vec4d colorOffsetHighlights = Vec4d(0.0, 0.0, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorCorrectionShadowsMax = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Shadows",
                   EnableIf = "overrideColorCorrectionShadowsMax", SliderMin = -1, SliderMax = 1,
                   DisplayName = "Shadows Max")
    float colorCorrectionShadowsMax = 0.09f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorCorrectionHighlightsMin = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Highlights",
                   EnableIf = "overrideColorCorrectionHighlightsMin", SliderMin = -1, SliderMax = 1,
                   DisplayName = "Highlights Min")
    float colorCorrectionHighlightsMin = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorCorrectionHighlightsMax = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Highlights",
                   EnableIf = "overrideColorCorrectionHighlightsMax", SliderMin = 1, SliderMax = 10,
                   DisplayName = "Highlights Max")
    float colorCorrectionHighlightsMax = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBlueCorrection = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Misc", EnableIf = "overrideBlueCorrection",
                   Min = 0, Max = 1, Help = "Reduces the purple shift of bright blue colors.")
    float blueCorrection = 0.6f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideExpandGamut = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Misc", EnableIf = "overrideExpandGamut", Min = 0,
                   SliderMax = 1, Help = "Pushes bright saturated colors outside the sRGB gamut.")
    float expandGamut = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideToneCurveAmount = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Misc", EnableIf = "overrideToneCurveAmount",
                   Min = 0, SliderMax = 1, Help = "Amount of the film curve that is applied.")
    float toneCurveAmount = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideSceneColorTint = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Misc", EnableIf = "overrideSceneColorTint",
                   NoAlpha)
    LinearColor sceneColorTint = LinearColor::White();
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
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideChromaticAberrationStartOffset = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Chromatic Aberration",
                   EnableIf = "overrideChromaticAberrationStartOffset", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Start Offset")
    float chromaticAberrationStartOffset = 0.0f;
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
    // Gaussian 단마다 크기(화면 폭 %)와 색, convolution 커널의 세기·크기·앞 필터다.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomGaussianIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian",
                   EnableIf = "overrideBloomGaussianIntensity", Min = 0, SliderMax = 8,
                   DisplayName = "Intensity")
    float bloomGaussianIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom1Size = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom1Size",
                   Advanced, Min = 0, SliderMax = 4, DisplayName = "#1 Size")
    float bloom1Size = 0.3f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom1Tint = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom1Tint",
                   Advanced, NoAlpha, DisplayName = "#1 Tint")
    LinearColor bloom1Tint = LinearColor(0.3465f, 0.3465f, 0.3465f);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom2Size = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom2Size",
                   Advanced, Min = 0, SliderMax = 8, DisplayName = "#2 Size")
    float bloom2Size = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom2Tint = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom2Tint",
                   Advanced, NoAlpha, DisplayName = "#2 Tint")
    LinearColor bloom2Tint = LinearColor(0.138f, 0.138f, 0.138f);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom3Size = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom3Size",
                   Advanced, Min = 0, SliderMax = 16, DisplayName = "#3 Size")
    float bloom3Size = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom3Tint = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom3Tint",
                   Advanced, NoAlpha, DisplayName = "#3 Tint")
    LinearColor bloom3Tint = LinearColor(0.1176f, 0.1176f, 0.1176f);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom4Size = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom4Size",
                   Advanced, Min = 0, SliderMax = 32, DisplayName = "#4 Size")
    float bloom4Size = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom4Tint = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom4Tint",
                   Advanced, NoAlpha, DisplayName = "#4 Tint")
    LinearColor bloom4Tint = LinearColor(0.066f, 0.066f, 0.066f);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom5Size = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom5Size",
                   Advanced, Min = 0, SliderMax = 64, DisplayName = "#5 Size")
    float bloom5Size = 30.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom5Tint = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom5Tint",
                   Advanced, NoAlpha, DisplayName = "#5 Tint")
    LinearColor bloom5Tint = LinearColor(0.066f, 0.066f, 0.066f);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom6Size = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom6Size",
                   Advanced, Min = 0, SliderMax = 128, DisplayName = "#6 Size")
    float bloom6Size = 64.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloom6Tint = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Gaussian", EnableIf = "overrideBloom6Tint",
                   Advanced, NoAlpha, DisplayName = "#6 Tint")
    LinearColor bloom6Tint = LinearColor(0.061f, 0.061f, 0.061f);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionIntensity", Min = 0, SliderMax = 1,
                   DisplayName = "Intensity")
    float bloomConvolutionIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionScatterDispersion = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionScatterDispersion", Min = 0, SliderMax = 20,
                   DisplayName = "Scatter Dispersion")
    float bloomConvolutionScatterDispersion = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionSize = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionSize", Advanced, Min = 0, SliderMax = 1,
                   DisplayName = "Scale")
    float bloomConvolutionSize = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionPreFilterMin = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionPreFilterMin", Advanced,
                   DisplayName = "Boost Min")
    float bloomConvolutionPreFilterMin = 7.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionPreFilterMax = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionPreFilterMax", Advanced,
                   DisplayName = "Boost Max")
    float bloomConvolutionPreFilterMax = 15000.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionPreFilterMultiplier = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionPreFilterMultiplier", Advanced,
                   DisplayName = "Boost Mult")
    float bloomConvolutionPreFilterMultiplier = 15.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionBufferScale = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionBufferScale", Advanced, Min = 0,
                   SliderMax = 1, DisplayName = "Buffer")
    float bloomConvolutionBufferScale = 0.133f;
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
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideHistogramLogMin = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideHistogramLogMin", Advanced,
                   SliderMin = -16, SliderMax = 0,
                   Help = "Darkest brightness of the metering histogram, in EV100.")
    float histogramLogMin = -10.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideHistogramLogMax = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideHistogramLogMax", Advanced,
                   SliderMin = 0, SliderMax = 20,
                   Help = "Brightest brightness of the metering histogram, in EV100.")
    float histogramLogMax = 20.0f;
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
    // 지역 노출.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureMethod = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure", EnableIf = "overrideLocalExposureMethod",
                   DisplayName = "Method")
    LocalExposureMethod localExposureMethod = LocalExposureMethod::Bilateral;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureHighlightContrastScale = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureHighlightContrastScale", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Highlight Contrast")
    float localExposureHighlightContrastScale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureShadowContrastScale = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureShadowContrastScale", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Shadow Contrast")
    float localExposureShadowContrastScale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureHighlightThreshold = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureHighlightThreshold", SliderMin = 0,
                   SliderMax = 4, DisplayName = "Highlight Threshold")
    float localExposureHighlightThreshold = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureShadowThreshold = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureShadowThreshold", SliderMin = 0, SliderMax = 4,
                   DisplayName = "Shadow Threshold")
    float localExposureShadowThreshold = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureDetailStrength = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureDetailStrength", SliderMin = 0, SliderMax = 4,
                   DisplayName = "Detail Strength")
    float localExposureDetailStrength = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureBlurredLuminanceBlend = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureBlurredLuminanceBlend", SliderMin = 0,
                   SliderMax = 1, DisplayName = "Blurred Luminance Blend")
    float localExposureBlurredLuminanceBlend = 0.6f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureBlurredLuminanceKernelSizePercent = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureBlurredLuminanceKernelSizePercent",
                   SliderMin = 0, SliderMax = 100,
                   DisplayName = "Blurred Luminance Kernel Size Percent")
    float localExposureBlurredLuminanceKernelSizePercent = 50.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureHighlightThresholdStrength = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureHighlightThresholdStrength", Advanced,
                   SliderMin = 0, SliderMax = 1, DisplayName = "Highlight Threshold Strength")
    float localExposureHighlightThresholdStrength = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureShadowThresholdStrength = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureShadowThresholdStrength", Advanced,
                   SliderMin = 0, SliderMax = 1, DisplayName = "Shadow Threshold Strength")
    float localExposureShadowThresholdStrength = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureMiddleGreyBias = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureMiddleGreyBias", Advanced, SliderMin = -15,
                   SliderMax = 15, DisplayName = "Middle Grey Bias")
    float localExposureMiddleGreyBias = 0.0f;
    // 렌즈·vignette·grain.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLensFlareIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Lens Flares", EnableIf = "overrideLensFlareIntensity",
                   SliderMin = 0, SliderMax = 16, DisplayName = "Intensity")
    float lensFlareIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideLensFlareTint = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Lens Flares", EnableIf = "overrideLensFlareTint", NoAlpha,
                   DisplayName = "Tint")
    LinearColor lensFlareTint = LinearColor::White();
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLensFlareBokehSize = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Lens Flares", EnableIf = "overrideLensFlareBokehSize",
                   SliderMin = 0, SliderMax = 32, DisplayName = "Bokeh Size")
    float lensFlareBokehSize = 3.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLensFlareThreshold = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Lens Flares", EnableIf = "overrideLensFlareThreshold",
                   SliderMin = 0.1, SliderMax = 32, DisplayName = "Threshold")
    float lensFlareThreshold = 8.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideLensFlareTints = false;
    ROCKS_PROPERTY(
        Edit, Category = "Lens|Lens Flares", EnableIf = "overrideLensFlareTints",
        Help = "Color of each flare. Alpha is its position along the line through the center.",
        DisplayName = "Tints")
    LinearColor lensFlareTints[8] = {
        LinearColor(1.0f, 0.8f, 0.4f, 0.6f),  LinearColor(1.0f, 1.0f, 0.6f, 0.53f),
        LinearColor(0.8f, 0.8f, 1.0f, 0.46f), LinearColor(0.5f, 1.0f, 0.4f, 0.39f),
        LinearColor(0.5f, 0.8f, 1.0f, 0.31f), LinearColor(0.9f, 1.0f, 0.8f, 0.27f),
        LinearColor(1.0f, 0.8f, 0.4f, 0.22f), LinearColor(0.9f, 0.7f, 0.7f, 0.15f)};
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideVignetteIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteIntensity",
                   SliderMin = 0, SliderMax = 1)
    float vignetteIntensity = 0.4f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideVignetteType = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteType",
                   Advanced)
    VignetteType vignetteType = VignetteType::CosineFourthLaw;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideVignetteCenter = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteCenter",
                   Advanced, SliderMin = 0, SliderMax = 1)
    Vec2d vignetteCenter = Vec2d(0.5, 0.5);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideVignetteColor = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteColor",
                   Advanced, NoAlpha)
    LinearColor vignetteColor = LinearColor::Black();
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideVignetteSize = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteSize",
                   Advanced, Min = 0, SliderMin = 0.1, SliderMax = 2)
    Vec2d vignetteSize = Vec2d(1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideVignetteSoftness = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteSoftness",
                   Advanced, Min = 0.001, SliderMax = 10)
    float vignetteSoftness = 5.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideSharpen = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideSharpen", Min = 0,
                   Max = 10, SliderMax = 2)
    float sharpen = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainIntensity",
                   SliderMin = 0, SliderMax = 1)
    float filmGrainIntensity = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainIntensityShadows = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainIntensityShadows",
                   SliderMin = 0, SliderMax = 1)
    float filmGrainIntensityShadows = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainIntensityMidtones = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainIntensityMidtones",
                   SliderMin = 0, SliderMax = 1)
    float filmGrainIntensityMidtones = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainIntensityHighlights = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainIntensityHighlights",
                   SliderMin = 0, SliderMax = 1)
    float filmGrainIntensityHighlights = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainShadowsMax = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainShadowsMax",
                   SliderMin = 0, SliderMax = 1)
    float filmGrainShadowsMax = 0.09f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainHighlightsMin = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainHighlightsMin",
                   SliderMin = 0, SliderMax = 1)
    float filmGrainHighlightsMin = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainHighlightsMax = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainHighlightsMax",
                   SliderMin = 1, SliderMax = 10)
    float filmGrainHighlightsMax = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideFilmGrainScale = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainScale",
                   SliderMin = 0, SliderMax = 4)
    Vec2d filmGrainScale = Vec2d(1.0, 1.0);
    // AO.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionIntensity", Min = 0, Max = 1,
                   DisplayName = "Intensity")
    float ambientOcclusionIntensity = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionStaticFraction = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionStaticFraction", Advanced, Min = 0, Max = 1,
                   DisplayName = "Static Fraction")
    float ambientOcclusionStaticFraction = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionRadius = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionRadius", Min = 0.1, SliderMax = 500,
                   DisplayName = "Radius")
    float ambientOcclusionRadius = 200.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionRadiusInWorldSpace = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionRadiusInWorldSpace", Advanced,
                   DisplayName = "Radius in World Space")
    bool ambientOcclusionRadiusInWorldSpace = false;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionFadeDistance = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionFadeDistance", Advanced, Min = 0,
                   SliderMax = 20000, Units = "Centimeters", DisplayName = "Fade Out Distance")
    float ambientOcclusionFadeDistance = 8000.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionFadeRadius = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionFadeRadius", Advanced, Min = 0,
                   SliderMax = 20000, Units = "Centimeters", DisplayName = "Fade Out Radius")
    float ambientOcclusionFadeRadius = 5000.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionPower = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionPower", Advanced, Min = 0.1, SliderMax = 8,
                   DisplayName = "Power")
    float ambientOcclusionPower = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionBias = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionBias", Advanced, Min = 0, SliderMax = 10,
                   DisplayName = "Bias")
    float ambientOcclusionBias = 3.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionQuality = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionQuality", Advanced, Min = 0, SliderMax = 100,
                   DisplayName = "Quality")
    float ambientOcclusionQuality = 50.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionMipBlend = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionMipBlend", Advanced, Min = 0.1,
                   SliderMax = 1, DisplayName = "Mip Blend")
    float ambientOcclusionMipBlend = 0.6f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionMipScale = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionMipScale", Advanced, Min = 0.5,
                   SliderMax = 4, DisplayName = "Mip Scale")
    float ambientOcclusionMipScale = 1.7f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionMipThreshold = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionMipThreshold", Advanced, Min = 0,
                   SliderMax = 0.1, DisplayName = "Mip Threshold")
    float ambientOcclusionMipThreshold = 0.01f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientOcclusionTemporalBlendWeight = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Occlusion",
                   EnableIf = "overrideAmbientOcclusionTemporalBlendWeight", Advanced, Min = 0,
                   SliderMax = 0.5, DisplayName = "Temporal Blend Weight")
    float ambientOcclusionTemporalBlendWeight = 0.1f;
    // 간접광·반사·path tracing.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDynamicGlobalIlluminationMethod = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination",
                   EnableIf = "overrideDynamicGlobalIlluminationMethod", DisplayName = "Method")
    DynamicGlobalIlluminationMethod dynamicGlobalIlluminationMethod =
        DynamicGlobalIlluminationMethod::None;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideIndirectLightingColor = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination",
                   EnableIf = "overrideIndirectLightingColor", Advanced, NoAlpha,
                   DisplayName = "Indirect Lighting Color")
    LinearColor indirectLightingColor = LinearColor::White();
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideIndirectLightingIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination",
                   EnableIf = "overrideIndirectLightingIntensity", Advanced, Min = 0, SliderMax = 4,
                   DisplayName = "Indirect Lighting Intensity")
    float indirectLightingIntensity = 1.0f;
    // 간접광 방식이 Ray Traced일 때의 값이다(Docs/Design/RayScene 9.3.2절).
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRayTracedGiMaxBounces = false;
    ROCKS_PROPERTY(
        Edit, Category = "Global Illumination|Ray Traced",
        EnableIf = "overrideRayTracedGiMaxBounces", Min = 1, Max = 8, DisplayName = "Max Bounces",
        Help = "How many times light bounces before it reaches a visible surface. Higher "
               "values brighten enclosed rooms and cost more.")
    int32 rayTracedGiMaxBounces = 1;
    // 간접광 방식이 Radia일 때의 값이다(Docs/Design/Renderer 37.5m절 7).
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaRayLightingMode = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaRayLightingMode", DisplayName = "Ray Lighting Mode",
                   Help = "How the surfaces hit by hardware rays are lit. Hit lighting needs "
                          "shaders cooked with ray hit materials.")
    RadiaRayLightingMode radiaRayLightingMode = RadiaRayLightingMode::Default;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaSceneLightingQuality = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaSceneLightingQuality", Min = 0.25, SliderMax = 2,
                   DisplayName = "Scene Lighting Quality")
    float radiaSceneLightingQuality = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaSceneDetail = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaSceneDetail", Min = 0.25, SliderMax = 4,
                   DisplayName = "Scene Detail")
    float radiaSceneDetail = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaSceneViewDistance = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaSceneViewDistance", Min = 1, SliderMax = 2097152,
                   DisplayName = "Scene View Distance")
    float radiaSceneViewDistance = 20000.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaSceneLightingUpdateSpeed = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaSceneLightingUpdateSpeed", Advanced, Min = 0.5,
                   SliderMax = 4, DisplayName = "Scene Lighting Update Speed")
    float radiaSceneLightingUpdateSpeed = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaFinalGatherQuality = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaFinalGatherQuality", Min = 0.25, SliderMax = 2,
                   DisplayName = "Final Gather Quality")
    float radiaFinalGatherQuality = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaFinalGatherLightingUpdateSpeed = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaFinalGatherLightingUpdateSpeed", Advanced, Min = 0.5,
                   SliderMax = 4, DisplayName = "Final Gather Lighting Update Speed")
    float radiaFinalGatherLightingUpdateSpeed = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaFinalGatherScreenTraces = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaFinalGatherScreenTraces", DisplayName = "Screen Traces")
    bool radiaFinalGatherScreenTraces = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaMaxTraceDistance = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaMaxTraceDistance", Min = 1, SliderMax = 2097152,
                   DisplayName = "Max Trace Distance")
    float radiaMaxTraceDistance = 20000.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaSurfaceCacheResolution = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaSurfaceCacheResolution", Min = 0.5, Max = 1,
                   DisplayName = "Surface Cache Resolution")
    float radiaSurfaceCacheResolution = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaDiffuseColorBoost = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaDiffuseColorBoost", Advanced, Min = 1, Max = 4,
                   DisplayName = "Diffuse Color Boost")
    float radiaDiffuseColorBoost = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaSkylightLeaking = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaSkylightLeaking", Advanced, Min = 0, Max = 1,
                   SliderMax = 0.02, DisplayName = "Skylight Leaking")
    float radiaSkylightLeaking = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaSkylightLeakingTint = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaSkylightLeakingTint", Advanced, NoAlpha,
                   DisplayName = "Skylight Leaking Tint")
    LinearColor radiaSkylightLeakingTint = LinearColor::White();
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaFullSkylightLeakingDistance = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaFullSkylightLeakingDistance", Advanced, Min = 0.1,
                   SliderMax = 2000, DisplayName = "Full Skylight Leaking Distance")
    float radiaFullSkylightLeakingDistance = 1000.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaAmbientOcclusionIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Global Illumination|Radia",
                   EnableIf = "overrideRadiaAmbientOcclusionIntensity", Advanced, Min = 0, Max = 1,
                   DisplayName = "Ambient Occlusion Intensity",
                   Help = "Strength of the darkening in small gaps of the indirect light.")
    float radiaAmbientOcclusionIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideReflectionMethod = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections", EnableIf = "overrideReflectionMethod",
                   DisplayName = "Method")
    ReflectionMethod reflectionMethod = ReflectionMethod::ScreenSpace;
    // 반사 방식이 Radia일 때의 값이다(Docs/Design/Renderer 37.5o절 7).
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaReflectionQuality = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Radia",
                   EnableIf = "overrideRadiaReflectionQuality", Min = 0.25, SliderMax = 2,
                   DisplayName = "Quality")
    float radiaReflectionQuality = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaReflectionScreenTraces = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Radia",
                   EnableIf = "overrideRadiaReflectionScreenTraces", DisplayName = "Screen Traces")
    bool radiaReflectionScreenTraces = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaReflectionMaxRoughness = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Radia",
                   EnableIf = "overrideRadiaReflectionMaxRoughness", Advanced, Min = 0, Max = 1,
                   DisplayName = "Max Roughness to Trace",
                   Help = "Rougher surfaces read the global illumination probes instead of tracing "
                          "their own rays.")
    float radiaReflectionMaxRoughness = 0.4f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaReflectionMaxBounces = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Radia",
                   EnableIf = "overrideRadiaReflectionMaxBounces", Min = 1, Max = 8,
                   DisplayName = "Max Reflection Bounces",
                   Help = "1 traces a single reflection ray, so mirrors inside mirrors stay dark. "
                          "Needs hardware ray tracing with hit lighting.")
    int32 radiaReflectionMaxBounces = 1;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideRadiaReflectionFrontLayer = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Radia",
                   EnableIf = "overrideRadiaReflectionFrontLayer",
                   DisplayName = "High Quality Translucency Reflections",
                   Help = "Trace reflections for the closest translucent surface too. Costs about "
                          "as much as the reflections of the opaque scene.")
    bool radiaReflectionFrontLayer = false;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideScreenSpaceReflectionIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Screen Space Reflections",
                   EnableIf = "overrideScreenSpaceReflectionIntensity", Min = 0, Max = 100,
                   DisplayName = "Intensity")
    float screenSpaceReflectionIntensity = 100.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideScreenSpaceReflectionQuality = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Screen Space Reflections",
                   EnableIf = "overrideScreenSpaceReflectionQuality", Min = 0, SliderMax = 100,
                   DisplayName = "Quality")
    float screenSpaceReflectionQuality = 50.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideScreenSpaceReflectionMaxRoughness = false;
    ROCKS_PROPERTY(Edit, Category = "Reflections|Screen Space Reflections",
                   EnableIf = "overrideScreenSpaceReflectionMaxRoughness", Min = 0.01, Max = 1,
                   DisplayName = "Max Roughness")
    float screenSpaceReflectionMaxRoughness = 0.6f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingMaxBounces = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing", EnableIf = "overridePathTracingMaxBounces",
                   Min = 0, Max = 100, DisplayName = "Max. Bounces")
    int32 pathTracingMaxBounces = 32;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingSamplesPerPixel = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing", EnableIf = "overridePathTracingSamplesPerPixel",
                   Min = 1, SliderMax = 65536, DisplayName = "Samples Per Pixel")
    int32 pathTracingSamplesPerPixel = 2048;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingMaxPathIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing",
                   EnableIf = "overridePathTracingMaxPathIntensity", Min = 1, Max = 65504,
                   DisplayName = "Max Path Intensity",
                   Help = "Clamp for the brightness that one bounced ray adds. Lower values remove "
                          "bright dots but lose energy.")
    float pathTracingMaxPathIntensity = 24.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingEnableEmissiveMaterials = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing",
                   EnableIf = "overridePathTracingEnableEmissiveMaterials",
                   DisplayName = "Emissive Materials",
                   Help = "Bounced light includes the emission of the surfaces it hits.")
    bool pathTracingEnableEmissiveMaterials = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingEnableReferenceDepthOfField = false;
    ROCKS_PROPERTY(
        Edit, Category = "Path Tracing",
        EnableIf = "overridePathTracingEnableReferenceDepthOfField",
        DisplayName = "Reference Depth Of Field",
        Help = "Trace camera rays through a lens instead of blurring the image afterwards.")
    bool pathTracingEnableReferenceDepthOfField = false;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingEnableReferenceAtmosphere = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing",
                   EnableIf = "overridePathTracingEnableReferenceAtmosphere",
                   DisplayName = "Reference Atmosphere",
                   Help = "Trace paths through the sky atmosphere instead of drawing the sky "
                          "passes. Sky lights are not used then.")
    bool pathTracingEnableReferenceAtmosphere = false;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingEnableDenoiser = false;
    ROCKS_PROPERTY(
        Edit, Category = "Path Tracing", EnableIf = "overridePathTracingEnableDenoiser",
        DisplayName = "Denoiser",
        Help = "Remove the remaining noise after the last sample. Needs a denoiser plugin.")
    bool pathTracingEnableDenoiser = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingIncludeEmissive = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing|Lighting Components",
                   EnableIf = "overridePathTracingIncludeEmissive", DisplayName = "Emissive",
                   Help = "Emission of directly visible surfaces.")
    bool pathTracingIncludeEmissive = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingIncludeDiffuse = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing|Lighting Components",
                   EnableIf = "overridePathTracingIncludeDiffuse", DisplayName = "Diffuse",
                   Help = "Direct diffuse light on visible surfaces.")
    bool pathTracingIncludeDiffuse = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingIncludeIndirectDiffuse = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing|Lighting Components",
                   EnableIf = "overridePathTracingIncludeIndirectDiffuse",
                   DisplayName = "Indirect Diffuse",
                   Help = "Light that bounces diffusely off visible surfaces.")
    bool pathTracingIncludeIndirectDiffuse = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingIncludeSpecular = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing|Lighting Components",
                   EnableIf = "overridePathTracingIncludeSpecular", DisplayName = "Specular",
                   Help = "Direct specular light on visible surfaces.")
    bool pathTracingIncludeSpecular = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingIncludeIndirectSpecular = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing|Lighting Components",
                   EnableIf = "overridePathTracingIncludeIndirectSpecular",
                   DisplayName = "Indirect Specular",
                   Help = "Reflections of other surfaces on visible surfaces.")
    bool pathTracingIncludeIndirectSpecular = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingIncludeVolume = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing|Lighting Components",
                   EnableIf = "overridePathTracingIncludeVolume", DisplayName = "Volume",
                   Help = "Direct light scattered inside visible water and glass.")
    bool pathTracingIncludeVolume = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overridePathTracingIncludeIndirectVolume = false;
    ROCKS_PROPERTY(Edit, Category = "Path Tracing|Lighting Components",
                   EnableIf = "overridePathTracingIncludeIndirectVolume",
                   DisplayName = "Indirect Volume",
                   Help = "Light that scatters more than once inside visible water and glass.")
    bool pathTracingIncludeIndirectVolume = true;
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
    // 조리개·렌즈 모양과 모바일 DOF.
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldEnabled = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field", EnableIf = "overrideDepthOfFieldEnabled",
                   DisplayName = "Enabled")
    bool depthOfFieldEnabled = true;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldMinFstop = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Camera", EnableIf = "overrideDepthOfFieldMinFstop",
                   Min = 0, Max = 32, DisplayName = "Maximum Aperture (min F-stop)")
    float depthOfFieldMinFstop = 1.2f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldBladeCount = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Camera", EnableIf = "overrideDepthOfFieldBladeCount",
                   Min = 4, Max = 16, DisplayName = "Number of diaphragm blades")
    int32 depthOfFieldBladeCount = 5;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldSqueezeFactor = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldSqueezeFactor", Min = 1, Max = 2,
                   DisplayName = "Squeeze Factor")
    float depthOfFieldSqueezeFactor = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldDepthBlurAmount = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldDepthBlurAmount", Min = 0.000001, Max = 100,
                   DisplayName = "Depth Blur km for 50%")
    float depthOfFieldDepthBlurAmount = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldDepthBlurRadius = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldDepthBlurRadius", Min = 0, SliderMax = 4,
                   DisplayName = "Depth Blur Radius")
    float depthOfFieldDepthBlurRadius = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldUseHairDepth = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldUseHairDepth", Advanced,
                   DisplayName = "Use Hair Depth")
    bool depthOfFieldUseHairDepth = false;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldPetzvalBokeh = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldPetzvalBokeh", Min = -10, Max = 10,
                   DisplayName = "Petzval Bokeh")
    float depthOfFieldPetzvalBokeh = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldPetzvalBokehFalloff = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldPetzvalBokehFalloff", Min = 0, SliderMax = 10,
                   DisplayName = "Petzval Bokeh Falloff")
    float depthOfFieldPetzvalBokehFalloff = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldPetzvalExclusionBoxExtents = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldPetzvalExclusionBoxExtents", Min = 0, Max = 1,
                   DisplayName = "Petzval Bokeh Exclusion Box")
    Vec2d depthOfFieldPetzvalExclusionBoxExtents = Vec2d(0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldPetzvalExclusionBoxRadius = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldPetzvalExclusionBoxRadius", Min = 0, Max = 1,
                   DisplayName = "Petzval Bokeh Exclusion Box Radius")
    float depthOfFieldPetzvalExclusionBoxRadius = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldAspectRatioScalar = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldAspectRatioScalar", Min = 0,
                   DisplayName = "Aspect Ratio Scalar")
    float depthOfFieldAspectRatioScalar = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldBarrelRadius = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldBarrelRadius", Min = 0, SliderMax = 100,
                   Units = "Centimeters", DisplayName = "Barrel Radius")
    float depthOfFieldBarrelRadius = 5.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldBarrelLength = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldBarrelLength", Min = 0, SliderMax = 150,
                   Units = "Centimeters", DisplayName = "Barrel Length")
    float depthOfFieldBarrelLength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldMatteBoxFlags = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Depth of Field",
                   EnableIf = "overrideDepthOfFieldMatteBoxFlags", DisplayName = "Matte Box Flags")
    PostProcessMatteBoxFlag depthOfFieldMatteBoxFlags[3] = {};
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldFocalRegion = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldFocalRegion", SliderMin = 0, SliderMax = 10000,
                   DisplayName = "Focal Region")
    float depthOfFieldFocalRegion = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldNearTransitionRegion = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldNearTransitionRegion", SliderMin = 0,
                   SliderMax = 10000, DisplayName = "Near Transition Region")
    float depthOfFieldNearTransitionRegion = 300.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldFarTransitionRegion = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldFarTransitionRegion", SliderMin = 0,
                   SliderMax = 10000, DisplayName = "Far Transition Region")
    float depthOfFieldFarTransitionRegion = 500.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldScale = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldScale", Min = 0, Max = 2, DisplayName = "Scale")
    float depthOfFieldScale = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldNearBlurSize = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldNearBlurSize", SliderMin = 0, SliderMax = 32,
                   DisplayName = "Near Blur Size")
    float depthOfFieldNearBlurSize = 15.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldFarBlurSize = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldFarBlurSize", SliderMin = 0, SliderMax = 32,
                   DisplayName = "Far Blur Size")
    float depthOfFieldFarBlurSize = 15.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldOcclusion = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldOcclusion", Advanced, Min = 0, Max = 1,
                   DisplayName = "Occlusion")
    float depthOfFieldOcclusion = 0.4f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldSkyFocusDistance = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldSkyFocusDistance", Advanced, Min = 0,
                   Max = 200000, DisplayName = "Sky Distance")
    float depthOfFieldSkyFocusDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideDepthOfFieldVignetteSize = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideDepthOfFieldVignetteSize", Advanced, SliderMin = 0,
                   SliderMax = 100, DisplayName = "Vignette Size")
    float depthOfFieldVignetteSize = 200.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideMobileHqGaussian = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Mobile Depth of Field",
                   EnableIf = "overrideMobileHqGaussian",
                   DisplayName = "High Quality Gaussian DoF on Mobile")
    bool mobileHqGaussian = false;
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
    // 머티리얼 노드 PostProcessVolumeFlagTest가 읽는 32 bit다(UE UserFlags).
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideUserFlags = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features", EnableIf = "overrideUserFlags",
                   DisplayName = "User Flags",
                   Help = "Bits that materials can test with the Post Process Volume Flag node.")
    int32 userFlags = 0;

    friend bool operator==(const PostProcessSettings&,
                           const PostProcessSettings&) noexcept = default;
};

// UE ClampMin·ClampMax 범위 안인지다(27.5절 — 비유한 값·범위 밖 enum은 거짓).
ROCKS_WORLD_API bool IsValidPostProcessSettings(const PostProcessSettings& settings) noexcept;

// 범위를 벗어난 유한 값을 가까운 끝으로 옮긴다(편집한 값에 쓴다 — UE PostEditChangeProperty·
// ClampMin·ClampMax). 비유한 값과 enum은 그대로 둔다.
ROCKS_WORLD_API void ClampPostProcessSettings(PostProcessSettings& settings) noexcept;

} // namespace rocks
