#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// view 화면 비율(render 크기 ÷ 출력 크기)의 사각형 계산이다(Docs/Design/Renderer 29.8절 RS6c). UE
// FSceneRenderer::ApplyResolutionFraction(크기 올림)·QuantizeViewRectMin(min을 8의 배수로 올림)과
// 같은 식이다. 호스트가 출력 사각형(창·분할 화면 칸)과 비율로 render 사각형을 만들어 ViewDesc에
// 넘기고, 렌더러는 render·출력 크기의 비가 허용 범위인지 확인한다.
//
// 사용 예(1280×720 창, 화면 비율 50%):
//   render::ScaledViewRect rect;
//   if (render::ScaleViewRect(IntVec2(0, 0), IntVec2(1280, 720), 0.5f, rect)) {
//       desc.viewRectMin = rect.min;    // (0, 0)
//       desc.renderSize = rect.size;    // 640×360
//       desc.outputRectMin = IntVec2(0, 0);
//       desc.outputSize = IntVec2(1280, 720);
//   }
namespace rocks::render {

// 화면 비율 범위(UE ISceneViewFamilyScreenPercentage
// kMinResolutionFraction·kMaxResolutionFraction)다.
inline constexpr float ViewMinResolutionFraction = 0.01f;
inline constexpr float ViewMaxResolutionFraction = 4.0f;
// render 사각형 min의 정렬(UE QuantizeViewRectMin — 8×8 타일 기능)이다.
inline constexpr int32 ViewRectMinAlignment = 8;
// 비율 범위를 정수로 대조할 때의 배수다(1 ÷ ViewMinResolutionFraction, ViewMaxResolutionFraction).
inline constexpr int32 ViewMinResolutionDivisor = 100;
inline constexpr int32 ViewMaxResolutionMultiple = 4;

// 자동 화면 비율(UE BasedOnDisplayResolution — BaseEngine.ini [Rendering.AutoScreenPercentage])의
// 표시·render 기준 높이(16:9 픽셀 수 = 높이² × 16/9)다.
inline constexpr double ViewAutoMinDisplayHeight = 720.0;
inline constexpr double ViewAutoMinRenderingHeight = 720.0;
inline constexpr double ViewAutoMidDisplayHeight = 2160.0;
inline constexpr double ViewAutoMidRenderingHeight = 1080.0;
inline constexpr double ViewAutoMaxDisplayHeight = 4320.0;
inline constexpr double ViewAutoMaxRenderingHeight = 1440.0;
inline constexpr double ViewAutoAspect = 1920.0 / 1080.0;

struct ScaledViewRect {
    IntVec2 min;
    IntVec2 size;
};

// 출력 사각형을 비율로 줄이거나 늘린 render 사각형이다. 크기 = ceil(출력 크기 × 비율), min =
// ceil(출력 min × 비율)을 8의 배수로 올림(축마다). 거짓: 출력 크기가 1보다 작음, 출력 min이 음수,
// 비율이 [ViewMinResolutionFraction, ViewMaxResolutionFraction] 밖(NaN 포함) — out은 바뀌지 않는다.
ROCKS_RENDERER_API bool ScaleViewRect(IntVec2 outputMin, IntVec2 outputSize, float fraction,
                                      ScaledViewRect& out) noexcept;

// 표시 픽셀 수(모든 view 출력 사각형 넓이 합)의 기본 화면 비율이다(UE ResolveResolutionFraction
// BasedOnDisplayResolution, PixelCountMultiplier 1). 720 기준 아래는 1, 4320 위는 1/3, 사이는 두
// 구간에서 render 픽셀 수를 선형 보간한 √(render ÷ 표시)다. 픽셀 수가 1보다 작으면 1로 본다.
ROCKS_RENDERER_API float AutoResolutionFraction(int64 displayPixelCount) noexcept;

// render 크기가 출력 크기의 허용 비율(축마다 ceil(출력 × 0.01) 이상, 출력 × 4 이하) 안인지다. 두
// 크기 모두 1 이상이어야 참이다.
ROCKS_RENDERER_API bool IsViewResolutionValid(IntVec2 renderSize, IntVec2 outputSize) noexcept;

} // namespace rocks::render
