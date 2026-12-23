#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/PostSettings.h>
#include <Renderer/ExposureIlluminance.h>

// 자동·수동 노출의 파라미터와 CPU 참조다(Docs/Design/Renderer 29.3절 RS6a). 파라미터는 UE 5.8
// GetEyeAdaptationParameters(PostProcessEyeAdaptation.cpp:593–772)와 같은 식이고, 평균·적응 한
// 걸음은 UE PostProcessHistogramCommon.ush
// ComputeAverageLuminanceWithoutOutlier·ComputeEyeAdaptation과 PostProcessEyeAdaptation.usf
// EyeAdaptationCommon을 double로 옮겼다. GPU 셰이더 /Engine/Private/PostProcess/EyeAdaptation.rsf가
// 같은 식을 float로 돌리고 self-test가 둘을 비교한다.
//
// 사용 예(view마다 한 프레임 — 평균은 histogram에서):
//   const render::EyeAdaptationParameters parameters =
//       render::ComputeEyeAdaptationParameters(view.post);
//   const double average = render::HistogramAverageLuminance(histogram, parameters);
//   const render::EyeAdaptationResult result =
//       render::EyeAdaptationStep(average, previous.exposureScale, deltaTime, cut, parameters);
namespace rocks::render {

// histogram bucket 수다(UE HISTOGRAM_SIZE).
inline constexpr uint32 PostHistogramBucketCount = 64;
// 18% 회색이다(UE kMiddleGrey).
inline constexpr double ExposureMiddleGrey = 0.18;
// 렌즈 감쇠(UE r.EyeAdaptation.LensAttenuation 기본)다. 흰점 휘도 최대 = 0.78 ÷ 감쇠 = 1이다.
inline constexpr double ExposureLensAttenuation = 0.78;
inline constexpr double ExposureLensAttenuationReference = 0.78;
// 지수 적응으로 바꾸는 거리(f-stop, UE r.EyeAdaptation.ExponentialTransitionDistance 기본)다.
inline constexpr double ExposureExponentialTransitionDistance = 1.5;
// histogram 0번 bucket 가중(UE r.EyeAdaptation.BlackHistogramBucketInfluence 기본 — 검정 배경을
// 빼고 센다)이다.
inline constexpr double ExposureBlackBucketInfluence = 0.0;
// 지수 적응 배율 M의 기준 프레임 간격(초, UE 1/60)이다.
inline constexpr double ExposureReferenceFrameTime = 1.0 / 60.0;
// 속도·노출·백분율 하한과 범위다(UE FMath::Max(…, 0.001)·max(0.0001, …)·Clamp(…, 1, 99)).
inline constexpr double ExposureMinSpeed = 0.001;
inline constexpr double ExposureMinValue = 0.0001;
inline constexpr double ExposureMinPercent = 1.0;
inline constexpr double ExposureMaxPercent = 99.0;
// 백분율이 이만큼 가까우면 평균이 1이다(UE 특례 — 0.0001).
inline constexpr double ExposurePercentEqualEpsilon = 0.0001;
// 노출 휘도 가중 방식(51.4.6절 PP1f2 — UE r.AutoExposure.LuminanceMethod)이다: 0 RGB 균등, 1 NTSC,
// 2 작업 색 공간(Rocks는 sRGB 고정 — Rec.709 계수).
inline constexpr int32 ExposureLuminanceMethodUniform = 0;
inline constexpr int32 ExposureLuminanceMethodNtsc = 1;
inline constexpr int32 ExposureLuminanceMethodWorkingColorSpace = 2;
inline constexpr double ExposureUniformLuminanceWeight = 1.0 / 3.0;
inline constexpr double ExposureNtscLuminanceWeights[3] = {0.3, 0.59, 0.11};
inline constexpr double ExposureRec709LuminanceWeights[3] = {0.2126390059, 0.7151686788,
                                                             0.0721923154};
// Basic 노출(51.4.2절 PP1b2 — UE AEM_Basic)의 상수다: 휘도 하한(UE LuminanceMin 0.0001), 사슬 첫
// 축소 pass가 알파에 넣는 log2 휘도 범위(UE BasicEyeAdaptationSetupPS clamp −10·20), subregion 격자
// 한 변(UE TGSIZE 16), 가중 하한(UE max(AdaptationWeightTexture, 0.05)), 빈 subregion 가중(UE
// 0.0000000001).
inline constexpr double ExposureBasicLuminanceMin = 0.0001;
inline constexpr double ExposureBasicLogMin = -10.0;
inline constexpr double ExposureBasicLogMax = 20.0;
inline constexpr uint32 ExposureBasicGridSide = 16;
inline constexpr double ExposureBasicMinWeight = 0.05;
inline constexpr double ExposureBasicEmptyWeight = 0.0000000001;
// 노출 보정 커브 LUT(51.4.2절 PP1b3 — UE r.EyeAdaptation.ExposureCompensationCurveLUT.NumSamples·
// MinX·MaxX 기본)다: 표본 수와 x(평균 장면 EV100) 범위, 표본 수 상한(51.4.6절 PP1f2 — Rocks 값).
inline constexpr uint32 ExposureCurveLutSize = 64;
inline constexpr double ExposureCurveLutMinEv = -10.0;
inline constexpr double ExposureCurveLutMaxEv = 20.0;
inline constexpr int32 ExposureCurveLutMaxSamples = 4096;
// view 노출 선택(51.4.6절 PP1f1)의 기본값과 범위다: 방식 override 없음(UE
// r.EyeAdaptation.MethodOverride −1), 품질(UE r.EyeAdaptationQuality 2), 고정 노출 EV100(UE
// FExposureSettings::FixedEV100 1), 렌즈 감쇠 하한(UE Max(감쇠, .01)), 지수 전환 거리 하한(UE는 0을
// 받지만 지수 배율이 무한이 된다 — 이름 있는 차이).
inline constexpr int32 ExposureNoMethodOverride = -1;
inline constexpr int32 ExposureOverrideHistogram = 1;
inline constexpr int32 ExposureOverrideBasic = 2;
inline constexpr int32 ExposureOverrideManual = 3;
inline constexpr int32 ExposureMinMethodOverride = -2;
inline constexpr int32 ExposureMaxMethodOverride = 3;
inline constexpr int32 ExposureBasicQuality = 1;
inline constexpr int32 ExposureDefaultQuality = 2;
inline constexpr int32 ExposureMaxQuality = 3;
inline constexpr float ExposureDefaultFixedEv100 = 1.0f;
inline constexpr double ExposureMinLensAttenuation = 0.01;
inline constexpr double ExposureMinTransitionDistance = 0.001;

// view 하나의 노출 선택이다(51.4.6절 PP1f1 — UE GetAutoExposureMethod·
// GetEyeAdaptationScalarParameters가 읽는 CVar·show flag·FExposureSettings·디버그 보기). 기본값은
// 이 선택이 생기기 전 결과와 같다. MakeRenderView가 CVar와 ViewDesc로 채운다.
struct EyeAdaptationOptions {
    // 방식 override(1 Histogram, 2 Basic, 3 수동, 그 밖 없음 — UE
    // r.EyeAdaptation.MethodOverride)다.
    int32 methodOverride = ExposureNoMethodOverride;
    // 노출 품질(1이면 자동 방식을 Basic으로 — UE r.EyeAdaptationQuality; ≤ 0은 showFlag가
    // 받는다)다.
    int32 quality = ExposureDefaultQuality;
    // show flag EyeAdaptation(끄면 수동·흰 점 1·보정 1)이다.
    bool showFlag = true;
    // 노출 디버그 보기(UE IsAutoExposureDebugMode — 흰 점 1·보정 1)다.
    bool debugView = false;
    // 고정 노출(UE FExposureSettings::bFixed·FixedEV100 — 흰 점 = luminanceMax × 2^EV100, 보정
    // 1)이다.
    bool fixedExposure = false;
    float fixedEv100 = ExposureDefaultFixedEv100;
    // 휘도 범위 확장(UE r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange — 끄면
    // luminanceMax 1, 밝기·histogram 범위가 휘도·log2 휘도 그대로)이다.
    bool extendLuminanceRange = true;
    double lensAttenuation = ExposureLensAttenuation;
    double blackBucketInfluence = ExposureBlackBucketInfluence;
    double transitionDistance = ExposureExponentialTransitionDistance;
    // 휘도 가중 방식(51.4.6절 PP1f2 — UE r.AutoExposure.LuminanceMethod)이다.
    int32 luminanceMethod = ExposureLuminanceMethodUniform;
    // 보정 커브 LUT(UE r.EyeAdaptation.ExposureCompensationCurveLUT·NumSamples·MinX·MaxX)다. 끄면
    // 커브는 CPU에서 직전 평균 장면 휘도로 읽는다(lastAverageSceneLuminance — 사슬이 채운다).
    bool curveLut = true;
    int32 curveLutSamples = static_cast<int32>(ExposureCurveLutSize);
    double curveLutMinX = ExposureCurveLutMinEv;
    double curveLutMaxX = ExposureCurveLutMaxEv;
    double lastAverageSceneLuminance = 0.0;
    // illuminance 노출 선택(51.4.6절 PP1f4 — UE r.AutoExposure.IgnoreMaterials)이다.
    ExposureIlluminanceOptions illuminance;
};

// 노출 미터링 mask의 CPU 값이다(51.4.2절 PP1b3 — mip 0 x 채널, 행 우선 width × height). values가
// 비면 mask가 없다(가중 1).
struct ExposureMeterMask {
    Span<const double> values;
    int32 width = 0;
    int32 height = 0;
};

// view 하나의 노출 파라미터다(UE FEyeAdaptationParameters의 쓰는 칸).
struct EyeAdaptationParameters {
    bool manual = false;
    // Basic 노출(장면 사슬 log 휘도 평균 — 51.4.2절 PP1b2)인가다. 거짓이고 manual도 거짓이면
    // histogram이다.
    bool basic = false;
    // 늘 바로 목표인가(수동, 노출 범위가 비었음, 음수 속도 — UE ForceTarget의 설정 몫)다.
    bool alwaysForceTarget = false;
    // histogram 위치 = log2(휘도) × scale + bias다.
    double histogramScale = 0.0;
    double histogramBias = 0.0;
    // histogram이 세는 가장 어두운 휘도(2^LogMin — Basic은 ExposureBasicLuminanceMin)와 흰점 휘도
    // 최대(렌즈 감쇠)다.
    double luminanceMin = 0.0;
    double luminanceMax = 1.0;
    // 뺄 백분율(0.01 – 0.99)이다.
    double lowPercent = 0.0;
    double highPercent = 0.0;
    // 목표 평균 휘도 범위(흰점 × 회색 배율)다.
    double minAverageLuminance = 0.0;
    double maxAverageLuminance = 0.0;
    double speedUp = 0.0;
    double speedDown = 0.0;
    double exponentialUpM = 0.0;
    double exponentialDownM = 0.0;
    double startDistance = ExposureExponentialTransitionDistance;
    // 회색 보정(2^bias — UE MiddleGreyExposureCompensation, 곡선 없음)이다.
    double compensation = 1.0;
    double blackBucketInfluence = ExposureBlackBucketInfluence;
    // 보정 커브를 쓸 수 있는가다(UE IsCurveLUTUsed의 view 몫 — 디버그 보기·고정 노출이면 거짓).
    bool curveAllowed = true;
    // 휘도 가중(51.4.6절 PP1f2 — UE LuminanceWeights)이다.
    double luminanceWeights[3] = {ExposureUniformLuminanceWeight, ExposureUniformLuminanceWeight,
                                  ExposureUniformLuminanceWeight};
    // 커브 LUT를 쓰는가(UE IsCurveLUTUsed — 커브 있음 ∧ CVar 켬 ∧ curveAllowed), LUT 표본 수와
    // texel 위치 = EV × curveLutScale + curveLutBias(쓰지 않으면 1 · 0 · 0 — 흰 LUT 한 칸)다.
    bool curveLut = false;
    uint32 curveLutSamples = 1;
    double curveLutMinX = ExposureCurveLutMinEv;
    double curveLutMaxX = ExposureCurveLutMaxEv;
    double curveLutScale = 0.0;
    double curveLutBias = 0.0;
    // LUT 밖 커브 보정(UE ExposureCompensationCurve — LUT를 쓰면 1, 아니면 직전 평균 장면 휘도의
    // CPU 커브 값; 디버그·고정·show flag 끔이면 1)이다.
    double compensationCurve = 1.0;
};

// 노출 한 걸음 결과다(UE EyeAdaptationBuffer[0] — GPU 노출 텍스처 RGBA와 같은 순서).
struct EyeAdaptationResult {
    // 장면 색에 곱할 노출 배율(보정 ÷ 적응 노출)이다.
    double exposureScale = 1.0;
    // 목표에 도달했을 때의 배율이다.
    double targetScale = 1.0;
    double averageLuminance = 0.0;
    double compensation = 1.0;
};

// 설정에서 파라미터를 만든다(UE 식 — 29.3절). 한 인자 판은 기본 선택이다.
ROCKS_RENDERER_API EyeAdaptationParameters
ComputeEyeAdaptationParameters(const PostSettings& settings) noexcept;
ROCKS_RENDERER_API EyeAdaptationParameters ComputeEyeAdaptationParameters(
    const PostSettings& settings, const EyeAdaptationOptions& options) noexcept;

// 노출 방식을 정한다(51.4.6절 PP1f1 — UE GetAutoExposureMethod 순서: 품질 1이면 자동 방식을
// Basic으로, override 1·2·3, show flag 끔이면 수동). 형식 넷 모두 세 방식을 지원한다.
ROCKS_RENDERER_API AutoExposureMethod
ResolveAutoExposureMethod(AutoExposureMethod method, const EyeAdaptationOptions& options) noexcept;

// 수동 노출의 물리 카메라 EV100이다(log2(N² × 셔터 × 100 ÷ max(1, ISO)), 끄면 0 — UE
// CalculateManualAutoExposure).
ROCKS_RENDERER_API double ManualExposureEv100(const PostSettings& settings) noexcept;

// 휘도 하나를 histogram 두 bucket에 나눠 더한다(UE PostProcessHistogram.usf — 0번 bucket 몫은 흑
// bucket 가중을 곱한다). luminance는 이미 max(…, LuminanceMin)을 거친 값이다. histogram은
// PostHistogramBucketCount 칸이다.
ROCKS_RENDERER_API void AccumulateHistogram(double luminance, double weight,
                                            const EyeAdaptationParameters& parameters,
                                            Span<double> histogram) noexcept;

// 외곽값을 뺀 평균 휘도다(UE ComputeAverageLuminanceWithoutOutlier). histogram은 bucket 수 칸이다.
ROCKS_RENDERER_API double
HistogramAverageLuminance(Span<const double> histogram,
                          const EyeAdaptationParameters& parameters) noexcept;

// Basic 노출이 사슬 첫 축소 pass에서 알파에 넣는 값이다(UE BasicEyeAdaptationSetupPS):
// histogram scale × clamp(log2 luminance, −10, 20) + bias. luminance는 이미 max(…, LuminanceMin)을
// 거친 노출 휘도(색 ÷ preExposure)다.
ROCKS_RENDERER_API double
BasicLogLuminanceAlpha(double luminance, const EyeAdaptationParameters& parameters) noexcept;

// Basic 노출의 평균 장면 휘도다(UE BasicEyeAdaptationCS — 사각형을 16 × 16 subregion으로 나눠
// subregion마다 가중 합(가중 = max(mask, 0.05) — mask는 texel (i, j)의 UV (i ÷ 폭, j ÷ 높이)로
// MeterMaskWeight, 없으면 1, 알파의 histogram bucket이 0이면 × 흑 bucket 가중, 빈 subregion은 (0,
// 10⁻¹⁰)), 합의 비를 log 휘도로 되돌려 exp2). alpha는 사슬 마지막 단(width × height, 행 우선)의
// 알파다. alpha가 width × height보다 작으면 Error를 남기고 0이다.
ROCKS_RENDERER_API double BasicAverageLuminance(Span<const double> alpha, int32 width, int32 height,
                                                const EyeAdaptationParameters& parameters,
                                                const ExposureMeterMask& mask = {}) noexcept;

// 미터링 mask 가중이다(UE AdaptationWeightTexture — mip 0 x를 화면 UV로 bilinear·clamp 표본, px =
// u × 폭 − 0.5). mask가 없으면 1이다.
ROCKS_RENDERER_API double MeterMaskWeight(const ExposureMeterMask& mask, double u,
                                          double v) noexcept;

// 휘도 가중 방식의 가중이다(51.4.6절 PP1f2 — UE :725–741). 범위 밖 방식은 균등이다(CVar 범위가
// 막는다).
ROCKS_RENDERER_API void ExposureLuminanceWeights(int32 method, double (&out)[3]) noexcept;

// 노출 보정 커브 LUT를 굽는다(UE CreateCurveLUT): 표본 i = half(2^EvaluatePostCurve(minX + (maxX −
// minX) ÷ (n − 1) × i, 0)), n = out 크기(1이면 x = minX — UE는 NaN, 이름 있는 차이). out이 비면
// 거짓이다. 한 인자 판은 기본 배치(64, −10, 20)다.
ROCKS_RENDERER_API bool BakeExposureCurveLut(const PostCurve& curve, double minX, double maxX,
                                             Span<uint16> out) noexcept;
ROCKS_RENDERER_API bool BakeExposureCurveLut(const PostCurve& curve, Span<uint16> out) noexcept;

// LUT texel 배율·치우침이다(51.4.6절 PP1f2): 배율 = (n − 1) ÷ (maxX − minX), 치우침 = −minX × 배율
// (UE GetExposureCompensationCurveLUTScaleBias의 texel 공간 꼴). maxX < minX면 배율이 음수라
// 내림차순 축을 읽고(UE와 같다), maxX == minX면 둘 다 0이다(위치 0 — UE는 0으로 나눔, 개정 552).
ROCKS_RENDERER_API void ExposureCurveLutScaleBias(uint32 samples, double minX, double maxX,
                                                  double& scale, double& bias) noexcept;

// 노출 보정 커브 배율이다(UE EyeAdaptationCommon :175–177): EV = log2(평균 ÷ 0.18 ÷ LuminanceMax)의
// texel 위치 EV × curveLutScale + curveLutBias를 [0, n − 1]로 자른 두 칸(half bit LUT)을 선형
// 보간한다. lut이 비면 1이다.
ROCKS_RENDERER_API double ExposureCurveFactor(Span<const uint16> lut, double averageLuminance,
                                              const EyeAdaptationParameters& parameters) noexcept;

// LUT 밖 커브 보정이다(UE GetAutoExposureCompensationFromCurve): 직전 평균 장면 휘도 L > 0이면
// 2^curve(log2(L ÷ luminanceMax) + log2(1 ÷ 0.18)), 아니면 1(커브가 없어도 1).
ROCKS_RENDERER_API double ExposureCompensationFromCurve(const PostCurve& curve,
                                                        double lastAverageSceneLuminance,
                                                        double luminanceMax) noexcept;

// 적응 한 걸음이다(UE EyeAdaptationCommon·ComputeEyeAdaptation). previousExposureScale은 직전 결과
// exposureScale(0이면 1로 본다), forceTarget이면 바로 목표다(cut·이력 없음 — 설정 몫은
// alwaysForceTarget). 회색 보정 = compensation × compensationCurve × curveFactor(LUT 값)다.
ROCKS_RENDERER_API EyeAdaptationResult EyeAdaptationStep(double averageLuminance,
                                                         double previousExposureScale,
                                                         double deltaTime, bool forceTarget,
                                                         const EyeAdaptationParameters& parameters,
                                                         double curveFactor = 1.0) noexcept;

// 고정 노출 배율이다(UE GetEyeAdaptationFixedExposure — 0.18 ÷ 평균 범위 가운데 × 보정).
ROCKS_RENDERER_API double FixedExposureScale(const EyeAdaptationParameters& parameters) noexcept;

} // namespace rocks::render
