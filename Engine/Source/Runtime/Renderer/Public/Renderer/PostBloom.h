#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostSettings.h>

// bloom(UE BM_SOG Gaussian 6단)의 계획과 커널 CPU 참조다(Docs/Design/Renderer 29.7절 RS6b). 단
// 크기는 UE GetDownscaledRect·GetDownscaledExtent, 반경은 GetBlurRadius, 커널은
// Compute1DGaussianFilterKernel과 같은 식이다. GPU 셰이더
// /Engine/Private/PostProcess/BloomBlur.rsf가 같은 커널을 float로 계산하고 렌더러 PostChainGpu가
// PlanBloom 결과로 pass를 넣는다.
//
// 사용 예(view 하나):
//   render::BloomPlan plan;
//   if (render::PlanBloom(viewRectMin, renderSize, view.post, plan)) {
//       for (uint32 stage = 0; stage < render::PostBloomStageCount; ++stage) { ...
//       plan.stages[stage] ... }
//   }
//   render::BloomKernel kernel;
//   render::ComputeBloomKernel(plan.stages[0].radius, kernel);
namespace rocks::render {

// 단 수(UE r.BloomQuality 5 → 6단)다.
inline constexpr uint32 PostBloomStageCount = PostSettings::BloomStageCount;
// 커널 표본 상한(UE r.Filter.LoopMode 0 — MAX_FILTER_COMPILE_TIME_SAMPLES 32)이다.
inline constexpr uint32 PostBloomMaxSamples = 32;
// 이 반경(픽셀) 이상이면 가로 pass 출력 폭을 반으로 줄인다(UE r.FastBlurThreshold 7).
inline constexpr double PostBloomFastBlurRadius = 7.0;
// Gaussian 모양 상수(UE LegacyCompatibilityConstant −16.7)다.
inline constexpr double PostBloomGaussianExponent = -16.7;
// 반경 하한(UE DELTA 0.00001)과 단을 건너뛰는 크기(UE SMALL_NUMBER 1e-8)다.
inline constexpr double PostBloomMinRadius = 0.00001;
inline constexpr double PostBloomMinStageSize = 1.0e-8;
// 단 크기(%) → 비율과 지름 → 반경이다(UE PercentToScale·DiameterToRadius).
inline constexpr double PostBloomPercentToScale = 0.01;
inline constexpr double PostBloomDiameterToRadius = 0.5;
// threshold가 이 값 이하면 끈다(UE BloomThreshold > −1).
inline constexpr float PostBloomThresholdOff = -1.0f;
// threshold 기울기(UE BloomLuminance × 0.5)다.
inline constexpr double PostBloomThresholdSlope = 0.5;
// sRGB 작업 공간 휘도 가중(UE LuminanceFactors — Rec.709 Y)이다.
inline constexpr double PostBloomLuminanceWeights[3] = {0.2126390059, 0.7151686788, 0.0721923154};

// 한 축 커널이다(위치는 표본 중심 기준 texel, 가중은 합 1).
struct BloomKernel {
    uint32 count = 0;
    double offsets[PostBloomMaxSamples] = {};
    double weights[PostBloomMaxSamples] = {};
};

// 축소 CS 갈래다(51.4.2절 PP1b1 — BloomDownsample.control.x): bilinear 하나(UE
// DOWNSAMPLE_QUALITY_LOW), 넷 평균(HIGH), 같은 크기 Load(bloom setup).
enum class BloomDownsampleMode : uint32 {
    Bilinear = 0,
    High = 1,
    Setup = 2,
};

// 장면 축소 사슬 단 수(UE FTextureDownsampleChain StageCount 6 — 단 0은 처리 해상도 장면 색)다.
inline constexpr uint32 PostSceneChainStageCount = 6;

// 처리 해상도(51.4.6절 PP1f3 — UE r.PostProcessing.QuarterResolutionDownsample 0·1·2)다:
// histogram·지역 노출 grid·장면 사슬·bloom 사슬의 입력 해상도이고 지수(view 크기 ÷ 2^지수)는 값
// + 1이다.
enum class PostProcessingResolution : uint32 {
    Half = 0,
    Quarter = 1,
    Eighth = 2,
};

inline constexpr uint32 LastPostProcessingResolution =
    static_cast<uint32>(PostProcessingResolution::Eighth);

constexpr uint32 PostProcessingResolutionExponent(PostProcessingResolution resolution) noexcept {
    return static_cast<uint32>(resolution) + 1;
}

// 단 하나의 계획이다. 단 0이 처리 해상도(기본 1/2 — UE Bloom1, 51.4.6절 PP1f3)다.
struct BloomStagePlan {
    // 단 텍스처 크기(원점 사각형)다.
    IntVec2 size;
    // 이 단을 blur하는가(UE Size > SMALL_NUMBER)다.
    bool blurred = false;
    // UE GetBlurRadius 반경(픽셀)이다. 커널은 이 값으로 만든다.
    double radius = 0.0;
    // 반경 ≥ 7이면 가로 pass 출력이 폭 올림 ÷ 2다.
    bool fast = false;
    IntVec2 horizontalSize;
    // 세로 pass 가중 배율(tint × (1/6) × 세기 × Gaussian 몫)이다.
    float tint[3] = {0.0f, 0.0f, 0.0f};
};

struct BloomPlan {
    BloomStagePlan stages[PostBloomStageCount];
    // threshold 사용 여부와 값이다.
    bool threshold = false;
    float thresholdValue = 0.0f;
};

// UE NormalDistributionUnscaled(CrossCenterWeight 0)다.
ROCKS_RENDERER_API double BloomGaussianWeight(double x, double radius) noexcept;

// UE GetBlurRadius다.
ROCKS_RENDERER_API double BloomBlurRadius(int32 width, double sizePercent) noexcept;

// UE Compute1DGaussianFilterKernel(표본 상한 32, 크기 배율 1, cross 0)이다.
ROCKS_RENDERER_API void ComputeBloomKernel(double radius, BloomKernel& out) noexcept;

// 크기를 divisor로 올림 나눔(최소 1)이다(UE GetDownscaledExtent).
ROCKS_RENDERER_API IntVec2 BloomDownscaledExtent(IntVec2 extent, IntVec2 divisor) noexcept;

// view 사각형에 UE GetDownscaledRect(min ÷ 2 내림, max ÷ 2 올림, 크기 최소 1)를 exponent번 건
// 크기다(51.4.6절 PP1f3). exponent 0이면 renderSize이고, 크기가 0 이하면 (0, 0)이다.
//   PostDownscaledSize(IntVec2(1, 1), IntVec2(61, 45), 2) == IntVec2(16, 12)
ROCKS_RENDERER_API IntVec2 PostDownscaledSize(IntVec2 viewRectMin, IntVec2 renderSize,
                                              uint32 exponent) noexcept;

// view 사각형의 half-res 장면 색 크기(PostDownscaledSize 지수 1)다.
ROCKS_RENDERER_API IntVec2 PostHalfResolutionSize(IntVec2 viewRectMin, IntVec2 renderSize) noexcept;

// 장면 축소 사슬 단마다의 크기다(51.4.2절 PP1b1 — UE FTextureDownsampleChain: 단마다 view 사각형에
// GetDownscaledRect를 다시 건다 — min ÷ 2 버림, max ÷ 2 올림(최소 1), 크기 = max − min, 최소 1).
// 단 i는 PostDownscaledSize 지수 exponent + i다(exponent = 처리 해상도 지수 — 51.4.6절 PP1f3, 기본
// 1이면 단 0이 PostHalfResolutionSize). 텍스처는 원점 사각형이지만 사각형끼리의 UV 대응이라 크기만
// 맞으면 UE와 같은 texel 값이다. view 시작이 홀수면 앞 단 크기의 올림 ÷ 2와 다르다. renderSize가 0
// 이하면 모두 (0, 0)이다.
//   IntVec2 sizes[PostSceneChainStageCount];
//   PostSceneChainSizes(IntVec2(4, 2), IntVec2(390, 236), sizes);   // 195×118, 98×60, 50×30 …
ROCKS_RENDERER_API void PostSceneChainSizes(IntVec2 viewRectMin, IntVec2 renderSize,
                                            IntVec2 (&out)[PostSceneChainStageCount],
                                            uint32 exponent = 1) noexcept;

// view 사각형의 bloom 계획이다. bloomIntensity × bloomGaussianIntensity가 0 이하면 거짓(bloom
// 없음)이다. 단 크기는 장면 사슬 크기(exponent = 처리 해상도 지수 — 51.4.6절 PP1f3)이고 반경은 그
// 단 폭으로 계산한다(UE GetBlurRadius — UV 범위는 해상도와 무관하다).
ROCKS_RENDERER_API bool PlanBloom(IntVec2 viewRectMin, IntVec2 renderSize,
                                  const PostSettings& settings, BloomPlan& out,
                                  uint32 exponent = 1) noexcept;

} // namespace rocks::render
