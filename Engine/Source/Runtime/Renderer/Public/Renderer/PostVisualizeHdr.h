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
    // illuminance 계 설명 두 줄(참) 또는 "not available" 한 줄(거짓)이다.
    bool illuminanceMeter = false;
};

// UE AddVisualizeHDRPass Overlay 람다의 줄을 넣는다(위치는 출력 사각형 왼쪽 위 기준 — canvas 목록
// 좌표, 가운데가 .5면 내림). 넣은 줄 수를 돌려준다(입력이 null이면 0).
ROCKS_RENDERER_API uint32 AddVisualizeHdrLabels(PostCanvasText& canvas, IntVec2 outputSize,
                                                const VisualizeHdrLabelInputs& inputs) noexcept;

} // namespace rocks::render
