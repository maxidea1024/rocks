#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostExposure.h>
#include <RenderData/PostSettings.h>

// HDR 가시화(Docs/Design/Renderer 51.4.5절 PP1e3 — UE PostProcessVisualizeHDR.cpp)의 canvas 글자
// 줄이다. 사슬(PostChainGpu)이 PS 뒤 canvas pass로 얹고, self-test CPU 참조가 같은 목록을 쓴다.
//
// 사용 예:
//   render::VisualizeHdrLabelInputs labelInputs;
//   labelInputs.settings = &settings;
//   labelInputs.eye = &eye;
//   render::PostCanvasText labels;
//   render::AddVisualizeHdrLabels(labels, renderSize, labelInputs);
namespace rocks::render {

// UE 람다의 위치 값이다: 첫 줄 (min + 30, min + 28 + 14), 줄 간격 14, 둘째 열 +250, 제목 뒤 +160,
// 계 설명(가운데 −10, −140·−40, 둘째 줄 +15), histogram 눈금(min x + 64 + 8, max y − 68 + 14, 폭 −
// 128 − 20, −5).
inline constexpr int32 VisualizeHdrLabelX = 30;
inline constexpr int32 VisualizeHdrLabelY = 28;
inline constexpr int32 VisualizeHdrLabelStep = 14;
inline constexpr int32 VisualizeHdrLabelColumn = 250;
inline constexpr int32 VisualizeHdrLabelChartGap = 160;
inline constexpr int32 VisualizeHdrMeterLabelShift = 10;
inline constexpr int32 VisualizeHdrIlluminanceLabelRise = 140;
inline constexpr int32 VisualizeHdrIlluminanceLabelLine = 15;
inline constexpr int32 VisualizeHdrLuminanceLabelRise = 40;
inline constexpr int32 VisualizeHdrTickX = 64 + 8;
inline constexpr int32 VisualizeHdrTickRise = 68;
inline constexpr int32 VisualizeHdrTickWidthTrim = 64 * 2 + 20;
inline constexpr int32 VisualizeHdrTickShift = 5;
inline constexpr int32 VisualizeHdrTickCount = 5;

// 글자 줄 입력이다(UE View·FinalPostProcessSettings 자리).
struct VisualizeHdrLabelInputs {
    const PostSettings* settings = nullptr;
    // 유효 노출 방식(manual·basic)과 LuminanceMax다(UE GetAutoExposureMethod·
    // LuminanceMaxFromLensAttenuation).
    const EyeAdaptationParameters* eye = nullptr;
    // 직전 평균 장면 휘도(UE View.GetLastAverageSceneLuminance — 0 이하면 EV100 0·커브 0)다.
    float lastAverageSceneLuminance = 0.0f;
    float preExposure = 1.0f;
    // 휘도 범위 확장(UE bExtendedLuminanceRange — 끄면 밝기·histogram 설정이 휘도·log2 휘도라
    // EV100으로 바꿔 찍는다, 51.4.6절 PP1f1 리뷰 S1-1)이다.
    bool extendLuminanceRange = true;
    // illuminance 계 설명 두 줄(참) 또는 "not available" 한 줄(거짓)이다.
    bool illuminanceMeter = false;
};

// UE AddVisualizeHDRPass Overlay 람다의 줄을 넣는다(위치는 출력 사각형 왼쪽 위 기준 — canvas 목록
// 좌표, 가운데가 .5면 내림). 넣은 줄 수를 돌려준다(입력이 null이면 0).
ROCKS_RENDERER_API uint32 AddVisualizeHdrLabels(PostCanvasText& canvas, IntVec2 outputSize,
                                                const VisualizeHdrLabelInputs& inputs) noexcept;

// illuminance 계 stamp(51.4.5절 PP1e4 — UE DebugProbes.usf ILLUMINANCEMETER)의 자리다: 가운데는
// view 가운데 위 100 px, 변 20(반변 10), 깊이 출력 0.999999(UE DeviceZ). 셰이더
// PostProcess/VisualizeHdr.rsf VisualizeHdrIlluminanceOffsetY·HalfSize와 같은 값이어야 한다. HDR
// 가시화 해상도의 픽셀 값이라 render 픽셀로는 해상도 비(UE ResolutionFraction — 시간 upsampling이면
// render ÷ 출력, 아니면 1)를 곱한다.
inline constexpr float IlluminanceMeterOffsetY = 100.0f;
inline constexpr float IlluminanceMeterHalfSize = 10.0f;
inline constexpr float IlluminanceMeterStampDeviceZ = 0.999999f;

// 장면 텍스처 픽셀 좌표의 계 사각형이다(가운데는 소수일 수 있다 — UE float 가운데).
struct IlluminanceMeterStamp {
    float centerX = 0.0f;
    float centerY = 0.0f;
    float halfSize = IlluminanceMeterHalfSize;
};

// view 사각형(min, render 크기)의 계 사각형이다: 가운데 = min + 크기 × 0.5 − (0, 100 f), 반변
// 10 f(f = resolutionFraction — UE DebugProbes.usf ResolutionFractionAndInv.x).
ROCKS_RENDERER_API IlluminanceMeterStamp ComputeIlluminanceMeterStamp(
    IntVec2 viewRectMin, IntVec2 renderSize, float resolutionFraction = 1.0f) noexcept;

// 계 stamp의 해상도 비다: HDR 가시화가 시간 upsampling 뒤 출력 해상도에서 돌면 render ÷ 출력 폭,
// 아니면 1(spatial upscale은 가시화 뒤라 1 — UE는 그때도 비를 곱해 계가 어긋난다, 이름 있는 차이).
ROCKS_RENDERER_API float IlluminanceMeterResolutionFraction(bool temporalUpsampling,
                                                            IntVec2 renderSize,
                                                            IntVec2 outputSize) noexcept;

// 정수 픽셀 (x, y)가 계 사각형 안인가다(셰이더와 같은 float 비교 — 경계는 빠진다, UE
// PixelMargin 0).
ROCKS_RENDERER_API bool IlluminanceMeterStampCovers(const IlluminanceMeterStamp& stamp, int32 x,
                                                    int32 y) noexcept;

struct RenderView;

// view가 GBuffer에 계를 stamp하는가다(UE ViewRequiresAndSupportsIlluminanceMeter): HDR 가시화(이미
// ¬wireframe) ∧ Deferred ∧ ¬capture face view(UE !bIsReflectionCapture). path tracing 조건은
// RenderMode::PathTracing이 들어오는 단계가 더한다(51.4.5절 PP1e4 이름 있는 의존).
ROCKS_RENDERER_API bool ViewUsesIlluminanceMeter(const RenderView& view,
                                                 bool captureFaceView) noexcept;

} // namespace rocks::render
