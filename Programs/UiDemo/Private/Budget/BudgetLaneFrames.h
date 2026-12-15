#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TraceModel;

} // namespace rocks

namespace rocks::ui::budget {

// 게임 lane이 측정 프레임을 감싸는 CPU 구간 이름이다(경우마다 하나 — 경우 순서대로 열린다).
inline constexpr StringView BudgetMeasureScope = "UiBudgetMeasure";

// 렌더 lane 프레임 하나의 CPU 시간(ms)이다(Docs/Design/UiToolkit 50.2절 "렌더 lane").
struct BudgetLaneFrame {
    // UiLaneRender 구간에서 아래 residual을 뺀 값이다(그래프 짓기와 pass 명령 기록 — UE
    // Slate::DrawWindow_RenderThread 대응).
    double ui = 0.0;
    // UiLaneExecute 구간 가운데 pass 구간 밖의 시간 합이다(장치 제출·present·획득 — UE
    // PresentWindow_RenderThread·GSwapBufferTime처럼 따로 본다).
    double residual = 0.0;
};

// model에서 caseIndex번째 BudgetMeasureScope 구간 안에서 시작하고 끝난 UiLaneRender 구간을 시작
// 순서대로 frames에 담는다(frames를 먼저 비운다). 측정 앞뒤에 실행기가 lane을 비우므로 구간 수는
// 측정 프레임 수와 같아야 한다 — 그 대조는 호출자가 한다.
//
// 사용 예:
//   Array<BudgetLaneFrame> frames(allocator);
//   if (auto read = ReadBudgetLaneFrames(model, 0, frames); !read) { ... }
//
// 오류: 측정 구간이 없으면 NotFound, tick 빈도가 0이거나 어느 스레드에 손실·끝 없는 구간·짝 없는
// 끝이 있으면 CorruptData(값을 지어내지 않는다), 할당 실패 OutOfMemory.
Result<void> ReadBudgetLaneFrames(const TraceModel& model, uint32 caseIndex,
                                  Array<BudgetLaneFrame>& frames) noexcept;

} // namespace rocks::ui::budget
