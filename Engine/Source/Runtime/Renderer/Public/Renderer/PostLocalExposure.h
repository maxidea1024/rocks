#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostSettings.h>
#include <Renderer/PostExposure.h>

// bilateral 지역 노출의 파라미터와 CPU 참조다(Docs/Design/Renderer 51.4.3절 PP1c). 파라미터는
// UE 5.8 GetLocalExposureParameters(PostProcessLocalExposure.cpp:193–251)와 같은 식이고, grid·지역
// 노출 식은 UE
// PostProcessHistogram.usf(BILATERAL_GRID)·PostProcessHistogramCommon.ush(CalculateLogLocalExposure·
// CalculateBaseLogLuminance)·PostProcessEyeAdaptation.usf(ComputeAverageLocalExposure·BasicEyeAdaptationCS)를
// double로 옮겼다. GPU 셰이더 /Engine/Private/PostProcess/LocalExposureGrid.rsf·EyeAdaptation.rsf·
// BasicEyeAdaptation.rsf가 같은 식을 float로 돌리고 self-test가 둘을 비교한다.
//
// 사용 예(view마다 한 프레임):
//   const render::EyeAdaptationParameters eye = render::ComputeEyeAdaptationParameters(view.post);
//   const render::LocalExposureParameters local = render::ComputeLocalExposureParameters(
//       view.post, eye, halfResSize, lastAverageSceneLuminance);
//   if (local.enabled) { ... grid·blurred를 만든다 ... }
namespace rocks::render {

// grid 깊이(UE BILATERAL_GRID_DEPTH — histogram bucket 수)다.
inline constexpr uint32 LocalExposureGridDepth = 32;
// grid CS group 한 변 thread 수와 thread 하나가 맡는 한 변 texel 수(UE THREADGROUP_SIZE 8·LOOP_SIZE
// 8 — group마다 64 × 64 texel 타일)다.
inline constexpr uint32 LocalExposureGroupSide = 8;
inline constexpr uint32 LocalExposureLoopSide = 8;
inline constexpr uint32 LocalExposureTileSide = LocalExposureGroupSide * LocalExposureLoopSide;
// grid 고정소수(UE PackTwoFloatToUINT32 — 배율 2^9, 반쪽 16 bit)다.
inline constexpr double LocalExposurePackScale = 512.0;
inline constexpr uint32 LocalExposurePackMask = 0xFFFFu;
inline constexpr uint32 LocalExposurePackShift = 16;
// 켜짐 판정 허용(UE FMath::IsNearlyEqual 기본 UE_SMALL_NUMBER)이다.
inline constexpr double LocalExposureNearlyEqualTolerance = 1.0e-8;
// histogram 평균 지역 노출의 가중 하한(UE max(0.0001f, Sum.y))이다.
inline constexpr double LocalExposureAverageMinWeight = 0.0001;
// grid 가중이 이보다 작으면 blurred 휘도로 대신한다(UE CalculateBaseLogLuminance 0.001).
inline constexpr double LocalExposureGridMinWeight = 0.001;
// blurred log 휘도의 입력 장면 사슬 단(0부터 — 1/32, UE BlurredLumMip 4)이다.
inline constexpr uint32 LocalExposureBlurredStage = 4;

// 처리 해상도 지수 exponent(1·2·3)의 blurred 입력 단이다(51.4.6절 PP1f3 — UE BlurredLumMip 4·3·2,
// 늘 1/32).
constexpr uint32 LocalExposureBlurredStageFor(uint32 exponent) noexcept {
    return LocalExposureBlurredStage + 1 - exponent;
}

// exposure fusion(51.4.4절 PP1d): 대비 → 노출 배율 지수 끝값(UE FMath::Lerp(6, 0, c)), 가중
// Gaussian 폭(UE ExposureWeight Sigma), CVar 기본값(UE r.LocalExposure.ExposureFusion.*)과 단 수
// 상한(int32 크기의 ⌊log2⌋ + 1)이다.
inline constexpr double ExposureFusionContrastStops = 6.0;
inline constexpr double ExposureFusionWeightSigma = 0.2;
inline constexpr float DefaultExposureFusionTargetLuminance = 0.5f;
inline constexpr int32 DefaultExposureFusionLevels = 16;
inline constexpr uint32 ExposureFusionMaxLevels = 32;
// 지역 노출 상수 블록 방식 값이다(localExposureMiddle.w — 51.4.4절 PP1d, UE LOCAL_EXPOSURE_MODE:
// 0 끔).
inline constexpr float LocalExposureBlockBilateral = 1.0f;
inline constexpr float LocalExposureBlockFusion = 2.0f;

// view 하나의 지역 노출 파라미터다(UE FLocalExposureParameters + 역 범위 둘 + grid 타일 수).
struct LocalExposureParameters {
    // Bilateral이고 LocalExposureEnabled면 참이다(그때만 grid·blurred를 만든다).
    bool enabled = false;
    // Fusion이고 LocalExposureEnabled면 참이다(51.4.4절 PP1d — 그때 대비 둘은 노출 배율이다).
    bool fusion = false;
    // 대비 배율(커브를 곱한 값 — Fusion이면 노출 배율 2^∓(6 − 6c))과 detail 배율이다.
    double highlightContrast = 1.0;
    double shadowContrast = 1.0;
    double detailStrength = 1.0;
    // bilateral·blurred 섞는 비다.
    double blurredLuminanceBlend = 0.0;
    // middle grey 보정(2^bias, 수동 노출이면 ÷ 노출 보정 — UE)이다.
    double middleGreyCompensation = 1.0;
    // grid UV scale(입력 크기 ÷ 64 ÷ 타일 수 — UE GetLocalExposureBilateralGridUVScale)이다.
    double gridUvScale[2] = {1.0, 1.0};
    // threshold(EV)와 역 범위(max(1 − strength, 0) — 51.4.3절 threshold 규칙)다.
    double highlightThreshold = 0.0;
    double shadowThreshold = 0.0;
    double highlightThresholdRangeInverse = 0.0;
    double shadowThresholdRangeInverse = 0.0;
    // grid 타일 수(LocalExposureGridTiles)다.
    IntVec2 gridTiles;
};

// 지역 노출이 켜져 있는가다(UE PostProcessing.cpp:799–805 — 대비 둘·detail이 1에서 10⁻⁸보다 멀거나
// 대비 커브가 있으면 참). 방식은 보지 않는다.
ROCKS_RENDERER_API bool LocalExposureEnabled(const PostSettings& settings) noexcept;

// grid 타일 수다(ceil(size ÷ 64) — UE FHistogramCS::GetThreadGroupCount(·, true)). 크기가 0 이하면
// (0, 0)이다.
ROCKS_RENDERER_API IntVec2 LocalExposureGridTiles(IntVec2 size) noexcept;

// 파라미터를 만든다(UE GetLocalExposureParameters). gridInputSize는 grid 입력(처리 해상도 장면 색
// — 51.4.6절 PP1f3) 크기, lastAverageSceneLuminance는 view 이력의 직전 평균 장면 휘도(PP1a — 0
// 이하면 대비 커브를 쓰지 않는다)다. 커브 x는 EV = log2(평균 ÷ LuminanceMax) + log2(1 ÷
// 0.18)이다(UE LuminanceToEV100). enabled = Bilateral && LocalExposureEnabled, fusion = Fusion &&
// LocalExposureEnabled다. Fusion이면 커브를 곱한 대비 c를 노출 배율로 바꾼다(UE :230–237 —
// highlight 2^−(6 − 6c), shadow 2^(6 − 6c)). visualize가 참이면(지역 노출 가시화 — 51.4.5절 PP1e2,
// UE PostProcessing.cpp:800 EngineShowFlags.VisualizeLocalExposure) 설정과 상관없이 켠다.
ROCKS_RENDERER_API LocalExposureParameters ComputeLocalExposureParameters(
    const PostSettings& settings, const EyeAdaptationParameters& eye, IntVec2 gridInputSize,
    double lastAverageSceneLuminance, bool visualize = false) noexcept;

// grid 표본 하나를 고정소수 uint로 싼다(UE PackTwoFloatToUINT32 — 위 16 bit 가중, 아래 16 bit 위치
// × 가중, 각각 uint(max(x × 512, 0)) & 0xFFFF — 음수는 0으로 자르는 이름 있는 규칙).
ROCKS_RENDERER_API uint32 PackLocalExposureSample(double weight, double weightedPosition) noexcept;

// CPU grid다(UE PostProcessHistogram.usf BILATERAL_GRID — GPU LocalExposureGrid.rsf와 같은
// quad·thread· 고정소수). luminance는 grid 입력 texel마다 노출 휘도(max(dot(색 ÷ preExposure,
// 가중), LuminanceMin) — 행 우선 size.x × size.y)다. out은 (타일 x + 타일 x 수 × (타일 y + 타일 y
// 수 × bucket))마다 (Σ log 휘도, Σ 가중) 둘, counts는 같은 칸마다 더한 표본 수(허용 계산용)다.
// 크기가 맞지 않으면 아무것도 쓰지 않고 거짓이다.
ROCKS_RENDERER_API bool BuildLocalExposureGrid(Span<const double> luminance, IntVec2 size,
                                               const EyeAdaptationParameters& eye, Span<double> out,
                                               Span<uint32> counts) noexcept;

// 지역 노출 log 배율이다(UE CalculateLogLocalExposure — threshold는 역 범위 규칙: t =
// saturate((|base − middle| − threshold) × 역 범위), T = t²(3 − 2t)).
ROCKS_RENDERER_API double CalculateLogLocalExposure(double logLuminance, double baseLogLuminance,
                                                    double logMiddleGrey, double highlightContrast,
                                                    double shadowContrast, double detailStrength,
                                                    const LocalExposureParameters& local) noexcept;

// 밑 log 휘도다(UE CalculateBaseLogLuminance — lerp(bilateral, blurred, blend) + log2 노출).
ROCKS_RENDERER_API double CalculateBaseLogLuminance(double bilateralLogLuminance,
                                                    double blurredLogLuminance, double blend,
                                                    double exposureScale) noexcept;

// histogram 노출의 평균 지역 노출이다(UE ComputeAverageLocalExposure): bucket i의 log 휘도 + log2
// 노출을 밑으로 detail 0 지역 노출을 histogram 값으로 가중 평균해 exp2(Σ ÷ max(0.0001, Σ 값)).
// middle grey는 log2(0.18 × compensation × local.middleGreyCompensation)이다(compensation은 노출 w
// — 커브 배율 포함). local.enabled가 거짓이면 1이다.
ROCKS_RENDERER_API double
AverageLocalExposureFromHistogram(Span<const double> histogram, double exposureScale,
                                  double compensation, const EyeAdaptationParameters& eye,
                                  const LocalExposureParameters& local) noexcept;

// Basic 노출의 평균 지역 노출이다(UE BasicEyeAdaptationCS COMPUTE_AVERAGE_LOCAL_EXPOSURE): 16 × 16
// subregion마다 가중 없는 알파 평균(빈 subregion은 (0, 10⁻¹⁰))의 log 휘도를 밑으로 detail 0 지역
// 노출 × 개수를 더해 exp2(합 ÷ 개수 합). alpha는 사슬 마지막 단 알파(width × height, 행 우선)다.
// alpha가 작으면 Error를 남기고 0, local.enabled가 거짓이면 1이다.
ROCKS_RENDERER_API double AverageLocalExposureBasic(Span<const double> alpha, int32 width,
                                                    int32 height, double exposureScale,
                                                    double compensation,
                                                    const EyeAdaptationParameters& eye,
                                                    const LocalExposureParameters& local) noexcept;

// GPU에서 읽은 지역 노출 텍스처다(51.4.3절 PP1c2 — CPU 표시·bloom 참조).
struct LocalExposureTextures {
    // grid(RGBA32Float — 칸 (x + 타일 x 수 × (y + 타일 y 수 × z))마다 float 넷, x = Σ log 휘도,
    // y = Σ 가중)와 타일 수다.
    Span<const float> grid;
    IntVec2 gridTiles;
    // blurred log 휘도(행 우선 x 값)와 크기다. 크기가 0이면 blurred는 0이다(UE BlackDummy).
    Span<const double> blurred;
    IntVec2 blurredSize;
};

// grid 표본이다(UVW = (uv × grid UV scale, (p × 31 + 0.5) ÷ 32), p = log 휘도 × scale + bias의
// trilinear·clamp — GPU LocalExposureSampleGrid와 같은 식). out = (Σ log 휘도, Σ 가중)이다. 지역
// 노출 가시화 ValidLookup(51.4.5절 PP1e2)과 밑 log 휘도가 쓴다. grid 크기가 맞지 않으면 Error를
// 남기고 거짓(out 0)이다.
ROCKS_RENDERER_API bool SampleLocalExposureGrid(double logLuminance, double u, double v,
                                                const LocalExposureTextures& textures,
                                                const EyeAdaptationParameters& eye,
                                                const LocalExposureParameters& local,
                                                double (&out)[2]) noexcept;

// 밑 log 휘도다(UE CalculateBaseLogLuminance UV판 — GPU LocalExposureApply.rsh와 같은 식): grid는
// UVW = (uv × grid UV scale, (p × 31 + 0.5) ÷ 32), p = log 휘도 × scale + bias의 trilinear·clamp
// 표본, Σ 가중 < 0.001이면 blurred(bilinear·clamp)로 대신하고 lerp(bilateral, blurred, blend) +
// log2 노출이다. 텍스처 크기가 맞지 않으면 Error를 남기고 0이다.
ROCKS_RENDERER_API double SampleBaseLogLuminance(double logLuminance, double exposureScale,
                                                 double u, double v,
                                                 const LocalExposureTextures& textures,
                                                 const EyeAdaptationParameters& eye,
                                                 const LocalExposureParameters& local) noexcept;

// 지역 노출 배율이다(UE tone map·bloom setup — GPU LocalExposureAt): color는 장면 색 ÷ preExposure,
// 휘도 = max(dot(color, 1/3), LuminanceMin), exp2(CalculateLogLocalExposure(log2 휘도 + log2 노출,
// 밑, log2(0.18 × compensation × middle grey 보정), 대비 둘, detail)). local.enabled가 거짓이면
// 1이다.
ROCKS_RENDERER_API double LocalExposureAt(const double (&color)[3], double exposureScale,
                                          double compensation, double u, double v,
                                          const LocalExposureTextures& textures,
                                          const EyeAdaptationParameters& eye,
                                          const LocalExposureParameters& local) noexcept;

// exposure fusion 피라미드 단 수다(UE AddLocalExposureFusionPass — clamp(levels, 1,
// ⌊log2(min(extent))⌋
// + 1), extent는 장면 색 텍스처 크기). extent가 비면 0이다.
//   ExposureFusionMipCount(IntVec2(320, 200), 16) == 8
ROCKS_RENDERER_API uint32 ExposureFusionMipCount(IntVec2 extent, int32 levels) noexcept;

// exposure fusion 단 크기다: 단 0 = renderSize, 단 i = UE GetDownscaledViewport(min ÷ 2, max =
// ⌈max ÷ 2⌉, 크기 ≥ 1). out 앞 count개를 채운다. count가 out보다 크거나 크기가 비면 거짓이다.
ROCKS_RENDERER_API bool ExposureFusionChainSizes(IntVec2 viewRectMin, IntVec2 renderSize,
                                                 uint32 count, Span<IntVec2> out) noexcept;

// exposure fusion 가중이다(UE ExposureWeight — exp2(−(value − target)² ÷ (2 × 0.2²))).
ROCKS_RENDERER_API double ExposureFusionWeight(double value, double target) noexcept;

// mirror 주소의 texel 번호다(D3D mirror — 주기 2N으로 접어 m < N이면 m, 아니면 2N − 1 − m). size가
// 0 이하면 0이다. GPU PostCommon.rsh PostMirrorIndex와 같다.
ROCKS_RENDERER_API int32 MirrorTexelIndex(int32 index, int32 size) noexcept;

} // namespace rocks::render
