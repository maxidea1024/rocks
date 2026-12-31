#pragma once

#include <Base/Types.h>
#include <RenderData/PostColorSettings.h>
#include <RenderData/PostConvolutionBloomSettings.h>
#include <RenderData/PostCurve.h>
#include <RenderData/PostDepthOfFieldSettings.h>
#include <RenderData/PostLensSettings.h>
#include <RenderData/PostMotionBlurSettings.h>
#include <RenderData/PostPathTracingSettings.h>
#include <RenderData/PostRadiaSettings.h>
#include <RenderData/PostSuperResolutionSettings.h>
#include <RenderData/RenderIds.h>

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

// 노출 방식이다(UE EAutoExposureMethod — 값은 UE와 다르고 이름만 대응한다, Docs/Design/Renderer
// 51.4.2절).
enum class AutoExposureMethod : uint8 {
    // 휘도 histogram의 외곽값을 뺀 평균에 맞춘다(UE AEM_Histogram).
    Histogram = 0,
    // 물리 카메라 EV100(또는 EV100 0)으로 고정한다(UE AEM_Manual).
    Manual = 1,
    // 장면 축소 사슬 마지막 단의 log 휘도 가중 평균에 맞춘다(UE AEM_Basic — PP1b2).
    Basic = 2
};

inline constexpr AutoExposureMethod LastAutoExposureMethod = AutoExposureMethod::Basic;

// 지역 노출 방식이다(UE ELocalExposureMethod — 값도 같다, Docs/Design/Renderer 51.4.3절 PP1c).
enum class LocalExposureMethod : uint8 {
    // 휘도 bilateral grid와 흐린 log 휘도로 밑 휘도를 정한다(UE Bilateral).
    Bilateral = 0,
    // 노출 셋을 Laplacian 피라미드로 섞는다(UE Fusion — 51.4.4절 PP1d — 대비 둘은 설정 값
    // 그대로이고 ComputeLocalExposureParameters가 노출 배율로 바꾼다).
    Fusion = 1
};

inline constexpr LocalExposureMethod LastLocalExposureMethod = LocalExposureMethod::Fusion;

// anti-aliasing 방식이다(UE EAntiAliasingMethod — Docs/Design/Renderer 29.8절 RS6c FXAA, 29.9절
// RS6d TAA).
enum class AntiAliasingMethod : uint8 {
    // 없음(UE AAM_None)이다.
    None = 0,
    // tone map 뒤 FXAA(UE AAM_FXAA — r.FXAA.Quality 4, preset 29)다.
    Fxaa = 1,
    // tone map 앞 HDR TAA(UE AAM_TemporalAA — Gen 4, r.TemporalAA.Quality 2, 기본
    // MainUpsampling)다. view projection에 jitter가 들어간다.
    TemporalAA = 2,
    // tone map 앞 temporal super resolution(UE AAM_TSR — 54장)이다. 늘 출력 크기로 만들고 view
    // projection에 jitter가 들어간다. 장치가 지원하지 않으면 TemporalAA로 그린다. 설정은
    // PostSettings::superResolution이다.
    TemporalSuperResolution = 4,
    // tone map 뒤 SMAA 1x(UE AAM_SMAA — 53.8절 FU8)다. 이력이 없다. 품질은 PostSettings::smaa다.
    Smaa = 5
};

// 이력을 쌓고 투영에 jitter를 넣는 방식인가다(UE IsTemporalAccumulationBasedMethod).
constexpr bool IsTemporalAntiAliasing(AntiAliasingMethod method) noexcept {
    return method == AntiAliasingMethod::TemporalAA ||
           method == AntiAliasingMethod::TemporalSuperResolution;
}

// render 크기 ≠ 출력 크기일 때 내장 spatial upscale 필터다(값은 UE r.Upscale.Quality와 같다 —
// 53.8절 FU8). 렌즈 왜곡의 재표본도 이 필터를 쓴다.
enum class UpscaleMethod : uint8 {
    Nearest = 0,
    Bilinear = 1,
    // 가장자리 방향으로만 흐리고 선명하게 한다(표본 여섯).
    Directional = 2,
    // Catmull-Rom 5표본이다. 기본이다.
    CatmullRom = 3,
    // Lanczos 3(표본 열셋)이다. 가장 또렷하지만 밝은 가장자리 옆에 띠가 생길 수 있다.
    Lanczos = 4,
    // 반지름 3 Gaussian에서 Laplacian을 뺀다(표본 서른둘). 빼는 양은 upscaleSoftness다.
    Gaussian = 5
};

inline constexpr UpscaleMethod LastUpscaleMethod = UpscaleMethod::Gaussian;

// SMAA가 가장자리를 찾는 방법이다(UE r.SMAA.EdgeMode).
enum class SmaaEdgeMode : uint8 {
    // 채널 차의 최댓값이다. 밝기가 같고 색만 다른 가장자리도 찾는다.
    Color = 0,
    Luma = 1
};

// SMAA 중간 결과를 화면에 보인다(UE r.SMAA.DebugVisualization).
enum class SmaaVisualization : uint8 {
    None = 0,
    // 왼쪽(빨강)·위(초록) 가장자리다.
    Edges = 1,
    // 이웃과 섞는 비율이다.
    Weights = 2,
    // 섞는 화소를 빨강으로 칠한 화면이다.
    Blended = 3
};

inline constexpr uint32 LastSmaaQuality = 3;

struct PostSmaaSettings {
    // 0(빠름)–3(가장 세밀함)이다(UE r.SMAA.Quality).
    uint32 quality = 2;
    SmaaEdgeMode edgeMode = SmaaEdgeMode::Color;
    SmaaVisualization visualization = SmaaVisualization::None;

    bool operator==(const PostSmaaSettings&) const noexcept = default;
};

// TemporalAA 자리의 temporal 업스케일러다(Docs/Design/Renderer 50.2절 D1 — UE plugin
// r.FidelityFX.FSR3.Enabled·r.NGX.DLSS.Enable 대응). antiAliasing이 temporal
// 방식(IsTemporalAntiAliasing)일 때만 뜻이 있다.
enum class TemporalUpscalerMethod : uint8 {
    // 내장 TAA·TAAU(29.9절)다.
    Builtin = 0,
    // AMD FidelityFX Super Resolution 3.1(UP2)이다.
    Fsr = 1,
    // NVIDIA DLSS Super Resolution(UP3)이다.
    Dlss = 2,
    // Intel XeSS Super Resolution(UP4)이다.
    XeSS = 3,
    // Apple MetalFX temporal scaler(UP6)다.
    MetalFx = 4,
    // 엔진의 temporal super resolution(54장)이다. AA 방식이 고르는 값이라 PostSettings에는 쓰지
    // 않는다(view 검사가 거부한다).
    SuperResolution = 5
};

// 외부 업스케일러 품질 모드다(50.2절 D2). Custom이면 화면 비율(render.screen_percentage)이고 그
// 밖이면 어댑터가 render 비율을 정한다.
enum class UpscalerQualityMode : uint8 {
    Custom = 0,
    // 출력 해상도 그대로 AA만(비율 1)이다.
    NativeAA = 1,
    Quality = 2,
    Balanced = 3,
    Performance = 4,
    UltraPerformance = 5
};

// DLSS Super Resolution의 모델이다(Docs/Design/Renderer 50.8a절). 글자는 NVIDIA가 붙인 preset
// 이름이다. K는 DLSS 4, L과 M은 DLSS 4.5의 모델이다.
enum class DlssModel : uint8 {
    // SDK가 품질 모드마다 정한다.
    Auto = 0,
    K = 1,
    L = 2,
    M = 3
};

// 화면 AO 방식이다(UE r.AmbientOcclusion.Method — Docs/Design/Renderer 30.4절 RS7c).
enum class AmbientOcclusionMethod : uint8 {
    // SSAO(UE 0 — 기본)다.
    Ssao = 0,
    // GTAO(UE 1 — Deferred만, Forward+는 SSAO)다.
    Gtao = 1
};

// 동적 GI 방식 요청이다(UE EDynamicGlobalIlluminationMethod — Docs/Design/Renderer 35.2절 RS11a,
// 계획 14.3절). 렌더러가 view마다 실제 방식으로 정한다(Renderer/IndirectLighting.h).
enum class DynamicGiMethod : uint8 {
    None = 0,
    // voxel cone tracing(SVOTI 형태)이다.
    VoxelConeTracing = 1,
    // Rocks 동적 GI(UE Lumen 대응)다.
    Radia = 2,
    // ray tracing GI(RayScene 필요)다.
    RayTraced = 3
};
inline constexpr uint8 LastDynamicGiMethod = 3;

// 반사 방식 요청이다(UE EReflectionMethod — 35.2절 RS11a). None이면 SSR을 그리지 않는다(반사
// capture·sky만).
enum class ReflectionMethod : uint8 {
    None = 0,
    ScreenSpace = 1,
    Radia = 2,
    RayTraced = 3
};
inline constexpr uint8 LastReflectionMethod = 3;

// ambient cubemap 항목 하나다(Docs/Design/Renderer 52.9절 TLV4b — UE
// FFinalPostProcessSettings::FCubemapEntry, 알파는 셰이더가 쓰지 않아 뺀다). cubemap은 호스트가
// 올린 TextureCube(mip 사슬)이고 tintMulScale은 섞기가 끝난 선형 색 배율(UE AmbientCubemapTint ×
// AmbientCubemapIntensity)이다.
struct PostAmbientCubemap {
    RenderTextureRef cubemap;
    float tintMulScale[3] = {0.0f, 0.0f, 0.0f};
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
    // tone map sharpen(UE Sharpen 기본 0)과 상한(UE GetSharpenSetting clamp 10)이다.
    static constexpr float DefaultSharpen = 0.0f;
    static constexpr float MaxSharpen = 10.0f;
    // bloom(UE BM_SOG, Docs/Design/Renderer 29.7절) 기본값이다. 단 1이 가장 큰 해상도(1/2)다.
    static constexpr uint32 BloomStageCount = 6;
    static constexpr float DefaultBloomIntensity = 0.675f;
    static constexpr float DefaultBloomGaussianIntensity = 1.0f;
    // −1 이하면 threshold가 없다(UE BloomThreshold −1).
    static constexpr float DefaultBloomThreshold = -1.0f;
    static constexpr float DefaultBloomSizeScale = 4.0f;
    static constexpr float DefaultBloomSizes[BloomStageCount] = {0.3f,  1.0f,  2.0f,
                                                                 10.0f, 30.0f, 64.0f};
    static constexpr float DefaultBloomTints[BloomStageCount] = {0.3465f, 0.138f, 0.1176f,
                                                                 0.066f,  0.066f, 0.061f};

    AutoExposureMethod exposureMethod = AutoExposureMethod::Histogram;
    // 노출 보정(f-stop — 2^bias를 곱한다, UE AutoExposureBias)이다.
    float exposureBias = DefaultExposureBias;
    // 자동 노출이 맞출 수 있는 장면 밝기 범위(EV100, UE AutoExposureMinBrightness·MaxBrightness)다.
    float exposureMinEv100 = DefaultExposureMinEv100;
    float exposureMaxEv100 = DefaultExposureMaxEv100;
    // 평균에서 뺄 어두운·밝은 쪽 백분율(UE AutoExposureLowPercent·HighPercent, [1, 99]로
    // 자른다)이다.
    float exposureLowPercent = DefaultExposureLowPercent;
    float exposureHighPercent = DefaultExposureHighPercent;
    // 밝아짐·어두워짐 적응 속도(UE AutoExposureSpeedUp·SpeedDown)다.
    float exposureSpeedUp = DefaultExposureSpeedUp;
    float exposureSpeedDown = DefaultExposureSpeedDown;
    // histogram 범위(EV100, UE HistogramLogMin·HistogramLogMax)다.
    float histogramLogMin = DefaultHistogramLogMin;
    float histogramLogMax = DefaultHistogramLogMax;
    // 노출 미터링 mask(UE AutoExposureMeterMask — Docs/Design/Renderer 51.4.2절 PP1b3)다. 빈 ref면
    // mask가 없다(가중 1). 호스트 계약은 2D 색(float로 읽히는) 텍스처이고 mip 0 x 채널을 쓴다.
    // 렌더러가 handle 표에서 찾고, Ready가 아니거나 slice가 1이 아니면 끄고 그 mask에 Warning 한
    // 번이다(형식·차원은 보지 않는다).
    RenderTextureRef autoExposureMeterMask;
    // 노출 보정 커브(UE AutoExposureBiasCurve — x 평균 장면 EV100, y 보정 f-stop)다. present가
    // 거짓이면 없다. 수동 노출도 빈 histogram 평균으로 곱한다(UE).
    PostCurve autoExposureBiasCurve;
    // 수동 노출의 물리 카메라다(UE DepthOfFieldFstop·CameraShutterSpeed(1/초)·CameraISO·
    // AutoExposureApplyPhysicalCameraExposure). 끄면 EV100 0이다.
    float cameraFstop = DefaultCameraFstop;
    float cameraShutterSpeed = DefaultCameraShutterSpeed;
    float cameraIso = DefaultCameraIso;
    bool applyPhysicalCameraExposure = true;
    // 피사계 심도(51.5절 PP2)다. 조리개는 위 cameraFstop이다. 기본은 초점 거리 0이라 그리지 않는다.
    PostDepthOfFieldSettings depthOfField;
    // motion blur(51.6절 PP3)다. 기본이 켜져 있지만 ViewDesc::realtimeUpdate인 view만 그린다.
    PostMotionBlurSettings motionBlur;
    // 색 보정과 톤 매핑 방식(51.8절 PP5a)이다. 기본은 보정이 없고 Filmic이다.
    PostColorSettings color;
    // filmic 곡선(UE Film*·BlueCorrection·ExpandGamut·ToneCurveAmount)이다.
    float filmSlope = DefaultFilmSlope;
    float filmToe = DefaultFilmToe;
    float filmShoulder = DefaultFilmShoulder;
    float filmBlackClip = DefaultFilmBlackClip;
    float filmWhiteClip = DefaultFilmWhiteClip;
    float blueCorrection = DefaultBlueCorrection;
    float expandGamut = DefaultExpandGamut;
    float toneCurveAmount = DefaultToneCurveAmount;
    // 화면 가장자리 어둡게(UE VignetteIntensity, 0이면 끔)다. 모양과 색은 lens가 정한다.
    float vignetteIntensity = DefaultVignetteIntensity;
    // 렌즈·필름 효과(51.7절 PP4)다. 기본은 모두 꺼져 있다.
    PostLensSettings lens;
    // anti-aliasing 방식이다(54.10절 TS5e — UE r.AntiAliasingMethod 4). 이력을 쌓는 방식은
    // ViewDesc::realtimeUpdate인 view만 쓰고, 아닌 view는 FXAA다.
    AntiAliasingMethod antiAliasing = AntiAliasingMethod::TemporalSuperResolution;
    // TAA가 MainUpsampling인가(29.9절 RS6d2 — UE r.TemporalAA.Upsampling 1, 화면 비율과 무관하게
    // 출력 크기로 쓴다)다. 거짓이면 Main(render 크기, Gaussian jitter) 뒤 spatial upscale이다.
    // 호스트는 CVar render.temporal_aa.upsampling을 준다.
    bool temporalUpsampling = true;
    // TemporalAA 자리의 업스케일러와 품질 모드다(50.5절 UP1 — 호스트는 CVar
    // render.temporal_upscaler·render.upscaler_quality를 준다). 고른 어댑터를 쓸 수 없으면 그
    // view는 내장 TAA이고 Warning 한 번이다.
    TemporalUpscalerMethod temporalUpscaler = TemporalUpscalerMethod::Builtin;
    UpscalerQualityMode upscalerQuality = UpscalerQualityMode::Custom;
    // 내부 sharpen이 있는 어댑터의 세기(50.6절 UP2d — FSR RCAS, 0–1, 0이면 끔 — UE
    // r.FidelityFX.FSR3.Sharpness 기본 0)다. 호스트는 CVar render.fsr.sharpness를 준다. 사슬 tone
    // map sharpen(sharpen)과 따로다.
    float upscalerSharpness = 0.0f;
    // DLSS의 모델이다(50.8a절). 업스케일러가 Dlss일 때만 뜻이 있다. 호스트는 CVar
    // render.dlss.model을 준다.
    DlssModel dlssModel = DlssModel::Auto;
    // 장면 색 알파(배경 보임 — 불투명 0, 빈 곳 1)를 TAA·tone map·FXAA·upscale을 거쳐 출력 알파로
    // 넘기는가다(Docs/Design/Renderer 46.4절 HO1 — UE r.PostProcessing.PropagateAlpha). 거짓이면
    // 출력 알파는 1이다. 호스트는 CVar render.post_processing.propagate_alpha를 준다.
    bool propagateAlpha = false;
    // render 크기 ≠ 출력 크기일 때 upscale 필터(UE r.Upscale.Quality 기본 3)다.
    UpscaleMethod upscaleMethod = UpscaleMethod::CatmullRom;
    // Gaussian upscale이 Laplacian을 빼는 정도([0, 1] — 1이면 다 뺀다, UE r.Upscale.Softness)와
    // upscale 출력의 선명화 세기([0, 1], UE r.Upscale.Sharpening)다. 크기가 같으면 쓰지 않는다.
    float upscaleSoftness = 1.0f;
    float upscaleSharpening = 0.0f;
    // antiAliasing이 Smaa일 때만 쓴다.
    PostSmaaSettings smaa;
    // antiAliasing이 TemporalSuperResolution일 때만 쓴다(54.1절 — 호스트는 CVar render.tsr.*를
    // 준다).
    PostSuperResolutionSettings superResolution;
    // tone map sharpen 세기(UE Sharpen — 0 끔, 1 보통, [0, 10]으로 자른다)다.
    float sharpen = DefaultSharpen;
    // 표시 색 8 bit 양자화 dither(UE BackbufferQuantizationDithering — UE는 끌 수 없고 끄는 값은
    // CPU 정확 대조용 Rocks 확장)다.
    bool quantizationDither = true;
    // 양자화 dither가 가정하는 채널의 비트 수다. 0이면 표시 대상의 8이다. 크게 하면 dither가
    // 약해진다. 호스트는 CVar render.post_processing.quantization_dither_bits를 준다.
    int32 quantizationDitherBits = 0;
    // bloom 방식(51.8.11절 PP5c)이다. 아래 Gaussian·threshold·크기·tint는 Standard만,
    // convolutionBloom은 Convolution만 쓴다.
    BloomMethod bloomMethod = BloomMethod::Standard;
    PostConvolutionBloomSettings convolutionBloom;
    // bloom 세기(UE BloomIntensity — 0이면 bloom pass가 없다)와 Gaussian 몫 배율(UE
    // BloomGaussianIntensity)이다.
    float bloomIntensity = DefaultBloomIntensity;
    float bloomGaussianIntensity = DefaultBloomGaussianIntensity;
    // 이 휘도(노출 뒤) 아래는 bloom에 들지 않는다(UE BloomThreshold, −1 이하면 끔).
    float bloomThreshold = DefaultBloomThreshold;
    // 단 크기(화면 폭 %) 배율(UE BloomSizeScale)이다.
    float bloomSizeScale = DefaultBloomSizeScale;
    // 단마다 크기(화면 폭 %, UE Bloom1Size–Bloom6Size)와 RGB tint(UE Bloom1Tint–Bloom6Tint)다.
    float bloomSizes[BloomStageCount] = {DefaultBloomSizes[0], DefaultBloomSizes[1],
                                         DefaultBloomSizes[2], DefaultBloomSizes[3],
                                         DefaultBloomSizes[4], DefaultBloomSizes[5]};
    float bloomTints[BloomStageCount][3] = {
        {DefaultBloomTints[0], DefaultBloomTints[0], DefaultBloomTints[0]},
        {DefaultBloomTints[1], DefaultBloomTints[1], DefaultBloomTints[1]},
        {DefaultBloomTints[2], DefaultBloomTints[2], DefaultBloomTints[2]},
        {DefaultBloomTints[3], DefaultBloomTints[3], DefaultBloomTints[3]},
        {DefaultBloomTints[4], DefaultBloomTints[4], DefaultBloomTints[4]},
        {DefaultBloomTints[5], DefaultBloomTints[5], DefaultBloomTints[5]}};

    // 지역 노출(Docs/Design/Renderer 51.4.3절 PP1c — UE LocalExposure*, Scene.cpp:525–534)
    // 기본값이다. 대비 둘·detail이 1이고 커브가 없으면 지역 노출이 꺼져 있다.
    static constexpr float DefaultLocalExposureContrastScale = 1.0f;
    static constexpr float DefaultLocalExposureDetailStrength = 1.0f;
    static constexpr float DefaultLocalExposureBlurredLuminanceBlend = 0.6f;
    static constexpr float DefaultLocalExposureBlurredLuminanceKernelSizePercent = 50.0f;
    static constexpr float DefaultLocalExposureThresholdStrength = 1.0f;

    // 방식(UE LocalExposureMethod)이다. 알 수 없는 값이면 view를 그리지 않는다.
    LocalExposureMethod localExposureMethod = LocalExposureMethod::Bilateral;
    // 밑 휘도가 middle grey보다 밝은·어두운 쪽의 대비 배율(UE LocalExposureHighlightContrastScale·
    // ShadowContrastScale — 1 미만이면 대비를 줄인다)과 평균 장면 EV100에 따른 곱 커브(UE
    // LocalExposureHighlightContrastCurve·ShadowContrastCurve — present가 거짓이면 없다)다.
    float localExposureHighlightContrastScale = DefaultLocalExposureContrastScale;
    float localExposureShadowContrastScale = DefaultLocalExposureContrastScale;
    PostCurve localExposureHighlightContrastCurve;
    PostCurve localExposureShadowContrastCurve;
    // 밑 휘도와의 차(detail)의 배율(UE LocalExposureDetailStrength)이다.
    float localExposureDetailStrength = DefaultLocalExposureDetailStrength;
    // bilateral 밑 휘도와 흐린 휘도를 섞는 비(UE LocalExposureBlurredLuminanceBlend — 0이면 흐린
    // 휘도를 만들지 않는다)와 흐림 커널 폭(화면 폭 %, UE
    // LocalExposureBlurredLuminanceKernelSizePercent)이다.
    float localExposureBlurredLuminanceBlend = DefaultLocalExposureBlurredLuminanceBlend;
    float localExposureBlurredLuminanceKernelSizePercent =
        DefaultLocalExposureBlurredLuminanceKernelSizePercent;
    // middle grey에서 이 EV 안은 대비를 바꾸지 않고(UE LocalExposureHighlightThreshold·
    // ShadowThreshold) 그 밖으로 얼마나 부드럽게 넘어가는가(UE …ThresholdStrength — 1이면 바로)다.
    float localExposureHighlightThreshold = 0.0f;
    float localExposureShadowThreshold = 0.0f;
    float localExposureHighlightThresholdStrength = DefaultLocalExposureThresholdStrength;
    float localExposureShadowThresholdStrength = DefaultLocalExposureThresholdStrength;
    // 지역 노출의 middle grey 보정(f-stop, UE LocalExposureMiddleGreyBias)이다.
    float localExposureMiddleGreyBias = 0.0f;

    // 화면 AO(Docs/Design/Renderer 30.4절 RS7c) 기본값이다(UE FPostProcessSettings —
    // Scene.cpp:567–581). 반경은 화면 공간이면 400 단위 기준(UE ÷ 400)이다.
    static constexpr float DefaultAmbientOcclusionIntensity = 0.5f;
    static constexpr float DefaultAmbientOcclusionStaticFraction = 1.0f;
    static constexpr float DefaultAmbientOcclusionRadius = 200.0f;
    static constexpr float DefaultAmbientOcclusionPower = 2.0f;
    static constexpr float DefaultAmbientOcclusionBias = 3.0f;
    static constexpr float DefaultAmbientOcclusionQuality = 50.0f;
    static constexpr float DefaultAmbientOcclusionMipBlend = 0.6f;
    static constexpr float DefaultAmbientOcclusionMipScale = 1.7f;
    static constexpr float DefaultAmbientOcclusionMipThreshold = 0.01f;
    static constexpr float DefaultAmbientOcclusionFadeDistance = 8000.0f;
    static constexpr float DefaultAmbientOcclusionFadeRadius = 5000.0f;
    static constexpr float DefaultAmbientOcclusionTemporalBlendWeight = 0.1f;
    // level 수 −1은 품질로 정한다(UE r.AmbientOcclusionLevels 기본)는 뜻이다.
    static constexpr int32 AutomaticAmbientOcclusionLevels = -1;

    // AO 세기(UE AmbientOcclusionIntensity — 0이면 AO pass가 없다, [0, 1])다.
    float ambientOcclusionIntensity = DefaultAmbientOcclusionIntensity;
    // 구운 조명에 화면 AO를 곱하는 비율(UE AmbientOcclusionStaticFraction — [0, 1], 0이면 pass를
    // 만들지 않는다, Docs/Design/Renderer 30.6.8절 RS7e3)이다. Deferred만 읽는다.
    float ambientOcclusionStaticFraction = DefaultAmbientOcclusionStaticFraction;
    // 표본 반경(UE AmbientOcclusionRadius — 0.1 미만이면 AO pass가 없다)과 그 단위(참이면 world
    // cm, 거짓이면 화면 공간 — UE AmbientOcclusionRadiusInWS)다.
    float ambientOcclusionRadius = DefaultAmbientOcclusionRadius;
    bool ambientOcclusionRadiusInWorldSpace = false;
    // 대비 지수(UE AmbientOcclusionPower)와 자기 가림 bias(UE AmbientOcclusionBias — ÷ 1000으로
    // 쓴다)다.
    float ambientOcclusionPower = DefaultAmbientOcclusionPower;
    float ambientOcclusionBias = DefaultAmbientOcclusionBias;
    // 품질(UE AmbientOcclusionQuality — [0, 100], level 수와 표본 수를 정한다)이다.
    float ambientOcclusionQuality = DefaultAmbientOcclusionQuality;
    // 낮은 해상도 level을 섞는 비율·level마다 반경 배율·깊이 유사 문턱(UE
    // AmbientOcclusionMipBlend·MipScale·MipThreshold)이다.
    float ambientOcclusionMipBlend = DefaultAmbientOcclusionMipBlend;
    float ambientOcclusionMipScale = DefaultAmbientOcclusionMipScale;
    float ambientOcclusionMipThreshold = DefaultAmbientOcclusionMipThreshold;
    // 이 깊이(cm)부터 AO가 사라지고 그 앞 FadeRadius(cm)에 걸쳐 옅어진다(UE
    // AmbientOcclusionFadeDistance·FadeRadius).
    float ambientOcclusionFadeDistance = DefaultAmbientOcclusionFadeDistance;
    float ambientOcclusionFadeRadius = DefaultAmbientOcclusionFadeRadius;
    // GTAO 시간 필터의 새 값 비율(UE AmbientOcclusionTemporalBlendWeight — 30.4절 RS7c3)이다.
    float ambientOcclusionTemporalBlendWeight = DefaultAmbientOcclusionTemporalBlendWeight;
    // 방식(UE r.AmbientOcclusion.Method — 호스트는 CVar render.ambient_occlusion.method를 준다)과
    // level 수(UE r.AmbientOcclusionLevels — −1이면 품질로, 0이면 AO 없음, 1–3, 호스트는 CVar
    // render.ambient_occlusion.levels를 준다)다.
    AmbientOcclusionMethod ambientOcclusionMethod = AmbientOcclusionMethod::Ssao;
    int32 ambientOcclusionLevels = AutomaticAmbientOcclusionLevels;

    // screen-space 반사 기본값이다(UE FPostProcessSettings — Scene.cpp:663–665).
    static constexpr float DefaultScreenSpaceReflectionIntensity = 100.0f;
    static constexpr float DefaultScreenSpaceReflectionQuality = 50.0f;
    static constexpr float DefaultScreenSpaceReflectionMaxRoughness = 0.6f;
    // 세기(%, UE ScreenSpaceReflectionIntensity [0, 100] — 1 미만이면 SSR이 없다), 품질(UE
    // ScreenSpaceReflectionQuality [0, 100] — r.SSR.Quality와 함께 등급을 정한다), 반사하는 최대
    // roughness(UE ScreenSpaceReflectionMaxRoughness [0.01, 1] — 그 절반부터 옅어진다)다(Renderer
    // 34.2절 RS10b).
    float screenSpaceReflectionIntensity = DefaultScreenSpaceReflectionIntensity;
    float screenSpaceReflectionQuality = DefaultScreenSpaceReflectionQuality;
    float screenSpaceReflectionMaxRoughness = DefaultScreenSpaceReflectionMaxRoughness;

    // 동적 GI·반사 방식 요청(UE DynamicGlobalIlluminationMethod·ReflectionMethod — 35.2절
    // RS11a)이다. 기본은 지금 동작(GI 없음, SSR)이다 — UE 새 프로젝트 기본은 Lumen 둘이고 Radia
    // 단계에서 다시 정한다.
    DynamicGiMethod dynamicGlobalIlluminationMethod = DynamicGiMethod::None;
    ReflectionMethod reflectionMethod = ReflectionMethod::ScreenSpace;
    // 간접광 색(선형 RGB)과 세기(UE IndirectLightingColor·IndirectLightingIntensity — 기본 흰색·1,
    // 세기 [0, ∞))다. 곱이 View 간접광 배율이다(정적 간접광·반사 capture 몫에 곱한다).
    float indirectLightingColor[3] = {1.0f, 1.0f, 1.0f};
    float indirectLightingIntensity = 1.0f;
    // GI 방식이 Radia일 때의 설정이다(37.5m절 7).
    PostRadiaSettings radia;
    // GI 방식이 RayTraced일 때 간접광이 튕기는 횟수(1–8)다(Docs/Design/RayScene 9.3.2절). 크면 방이
    // 밝아지고 그만큼 비싸다. render.ray_traced_gi.max_bounces가 0 이상이면 그것이 먼저다.
    uint32 rayTracedGiMaxBounces = 1;

    // 경로 추적 view의 설정이다(Docs/Design/RayScene 10장).
    PostPathTracingSettings pathTracing;

    // ambient cubemap 목록(52.9절 TLV4b — UE FFinalPostProcessSettings::ContributingCubemaps,
    // 섞기가 끝난 목록)이다. 앞 ambientCubemapCount개만 뜻이 있다. 이름 있는 차이: UE 목록은 길이
    // 제한이 없다 — Rocks는 고정 MaxAmbientCubemaps개(값 타입)다. 호스트는
    // UpdatePostAmbientCubemap으로 채운다(World 설정 섞기는 PP6). Deferred view만 그린다(합성
    // pass·반투명 조명 볼륨).
    static constexpr uint32 MaxAmbientCubemaps = 4;
    PostAmbientCubemap ambientCubemaps[MaxAmbientCubemaps];
    uint32 ambientCubemapCount = 0;

    // 머티리얼 노드 PostProcessVolumeFlagTest가 읽는 32 bit다(51.9.7절 PP6d — UE UserFlags).
    uint32 userFlags = 0;
};

// jitter와 내장 TAA가 출력 해상도로 쌓는가다(Renderer 50.5절 3). temporalUpsampling이거나, 외부
// 방식을 골랐거나, AA가 TemporalSuperResolution이다. AA가 temporal 방식일 때만 뜻이 있다.
constexpr bool UsesTemporalUpsampling(const PostSettings& post) noexcept {
    return post.temporalUpsampling || post.temporalUpscaler != TemporalUpscalerMethod::Builtin ||
           post.antiAliasing == AntiAliasingMethod::TemporalSuperResolution;
}

// ambient cubemap 하나를 목록에 섞는다(52.9절 TLV4b — UE FFinalPostProcessSettings::UpdateEntry).
// weight가 NaN이거나 0 이하면 바꾸지 않고(참), 1을 넘으면 1로 자른다. 앞에서부터 같은 cubemap이면
// lerp(기존, 새, w), 다른 cubemap이면 × (1 − w)이고, 그 뒤 거의 검정(UE IsAlmostBlack — 세 성분
// 모두 제곱 < 10⁻⁵)이 된 항목은 순서를 지키며 뺀다. 같은 cubemap이 없었으면 새 색 × w가 거의
// 검정이 아닐 때 끝에 더한다. 빈 cubemap ref이거나 더할 자리가 없으면(MaxAmbientCubemaps) 거짓이다
// — 앞 항목의 갱신은 그대로 남는다(호출자가 알린다).
// 예: UpdatePostAmbientCubemap(post, cube, {1.0f, 1.0f, 1.0f}, 0.5f)는 빈 목록에 색 0.5를 더한다.
ROCKS_RENDERDATA_API bool UpdatePostAmbientCubemap(PostSettings& settings, RenderTextureRef cubemap,
                                                   const float (&tintMulScale)[3],
                                                   float weight) noexcept;

} // namespace rocks::render
