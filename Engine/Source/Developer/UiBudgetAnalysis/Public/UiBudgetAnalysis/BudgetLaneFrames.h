#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TraceAnalysis/TraceModel.h>

namespace rocks::ui::budget {

// 예산 측정이 읽는 CPU 구간 이름이다(Docs/Design/UiToolkit 50.2절 "렌더 lane").
// 게임 lane이 측정 프레임을 감싸는 구간이다(경우마다 하나 — 경우 순서대로 열린다).
inline constexpr StringView BudgetMeasureScope = "UiBudgetMeasure";
// UiLaneRenderer가 렌더 lane 프레임마다 남기는 구간이다(Render 전체와 대상 하나의 그래프 짓기).
inline constexpr StringView BudgetLaneRenderScope = "UiLaneRender";
inline constexpr StringView BudgetLaneBuildScope = "UiLaneBuild";
// RenderGraph가 장치 제출(present 포함)과 스왑 체인 획득에 남기는 구간이다.
inline constexpr StringView BudgetGraphSubmitScope = "GraphSubmit";
inline constexpr StringView BudgetGraphAcquireScope = "GraphAcquire";

// 모델에 없는 구간 이름의 id다(FindBudgetScopeNameId가 못 찾았을 때).
inline constexpr uint32 BudgetMissingScopeName = NumericLimits<uint32>::Max();

// ReadBudgetLaneFrames가 찾는 구간 이름 id다. 측정 구간 밖은 없어도 된다(그 구간이 없는 것으로
// 센다 — 짓기·잔여 0, 렌더 구간이 없으면 프레임 0개).
struct BudgetLaneScopeIds {
    uint32 measure = BudgetMissingScopeName;
    uint32 render = BudgetMissingScopeName;
    uint32 build = BudgetMissingScopeName;
    uint32 submit = BudgetMissingScopeName;
    uint32 acquire = BudgetMissingScopeName;
};

// 렌더 lane 프레임 하나의 CPU 시간(ms)이다(50.2절 "렌더 lane").
struct BudgetLaneFrame {
    // UiLaneRender 길이에서 residual을 뺀 값이다(셰이더 교체 확인, 그래프 짓기,
    // compile·업로드·전이· pass 기록·정리 — 판정 값).
    double ui = 0.0;
    // UiLaneRender 바로 아래 UiLaneBuild 길이의 합이다(UE Slate::DrawWindow_RenderThread 대응 —
    // 보고만).
    double build = 0.0;
    // UiLaneRender 안 GraphSubmit·GraphAcquire 길이의 합이다(장치 제출·present·획득 — UE
    // PresentWindow_RenderThread·GSwapBufferTime처럼 따로 보고만 한다).
    double residual = 0.0;
};

// model의 구간 이름 표에서 name의 id를 찾는다(CPU·GPU 구간이 같은 이름 표를 쓴다). 구간에 쓰인
// id만 본다. 없으면 BudgetMissingScopeName이다.
//
// 사용 예:
//   const uint32 render = FindBudgetScopeNameId(model, BudgetLaneRenderScope);
ROCKS_UIBUDGETANALYSIS_API uint32 FindBudgetScopeNameId(const TraceModel& model,
                                                        StringView name) noexcept;

// 위 다섯 이름의 id를 한 번에 찾는다.
ROCKS_UIBUDGETANALYSIS_API BudgetLaneScopeIds
FindBudgetLaneScopeIds(const TraceModel& model) noexcept;

// caseIndex번째 측정 구간(ids.measure — 끝난 것만, 스레드 순·시작 순으로 센다) 안에서 시작하고 끝난
// 렌더 구간마다 프레임 하나를 frames에 담는다(frames를 먼저 비운다 — 스레드 순, 스레드 안 시작 순).
// 측정 앞뒤에 실행기가 lane을 비우므로 프레임 수는 측정 프레임 수와 같아야 한다 — 그 대조는
// 호출자가 한다. 측정 창 뒤에 시작한 구간은 끝이 없어도 보지 않는다.
//
// 사용 예:
//   Array<BudgetLaneFrame> frames(allocator);
//   auto read = ReadBudgetLaneFrames(model.Threads().View(), FindBudgetLaneScopeIds(model), 0,
//                                    model.Decoder().Header().tickFrequency, frames);
//
// 인자: threads는 TraceModel::Threads(구간이 시작 순이고 깊이가 맞다), tickFrequency는 초당 tick.
// 오류: 측정 구간이 없으면 NotFound. tick 빈도가 0이거나, 어느 스레드에 손실 기록·짝 없는 끝이
// 있거나(trace 전체 — 손실에는 tick이 없어 창으로 좁히지 못한다), 창 안에서 시작한 렌더 구간·그
// 안의 짓기·제출·획득 구간에 끝이 없으면 CorruptData(값을 지어내지 않는다). 할당 실패 OutOfMemory.
// 수명: frames만 쓴다. threads는 호출 동안만 읽는다.
ROCKS_UIBUDGETANALYSIS_API Result<void>
ReadBudgetLaneFrames(Span<const TraceModelThread> threads, const BudgetLaneScopeIds& ids,
                     uint32 caseIndex, uint64 tickFrequency,
                     Array<BudgetLaneFrame>& frames) noexcept;

} // namespace rocks::ui::budget
