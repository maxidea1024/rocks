#pragma once

#include "BudgetResult.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::ui::budget {

// 한 실행의 조건이다(결과 JSON 머리 — Docs/Design/UiToolkit 50.2절 "결과").
struct BudgetRunInfo {
    StringView scene;
    StringView backend;
    StringView adapter;
    StringView configuration;
    // 참이면 렌더 lane Thread 방식(판정함), 거짓이면 inline(참고 — 판정하지 않음)이다.
    bool threadLane = true;
    uint32 warmupFrames = 0;
    uint32 minimumWarmupMilliseconds = 0;
    uint32 frames = 0;
    uint32 width = 0;
    uint32 height = 0;
    float scale = 1.0f;
    // 가상화 비교 묶음의 경우 수다(0이면 비교하지 않는다 — VirtualList는 크기 셋).
    uint32 comparisonGroup = 0;
};

// cases를 목표와 대조한다(threadLane일 때만 — 아니면 참). 넘은 항목마다 Error를 남기고 하나라도
// 넘으면 거짓이다. 판정 항목: 그리기 Element 수(기대값이 있을 때), 게임 lane·렌더 lane UI CPU·GPU
// 바쁜 시간 p95(목표가 0이 아닐 때), 비교 묶음의 횟수(경우마다 다시 쓴 줄 ≥ 측정 프레임 수·만든
// 줄 0, 만든 줄·다시 쓴 줄·할당이 크기마다 같고 Refresh·RebuildTops·RebuildHierarchy가 0)와 상대
// 시간(가장 큰 크기 p95 ≤ 가장 작은 크기 p95 × 1.25 + 0.05 ms).
bool JudgeBudget(const BudgetRunInfo& info, const BudgetTargets& targets,
                 Span<const BudgetCaseResult> cases) noexcept;

// 경우마다 요약을 Info로 남긴다.
void LogBudget(const BudgetRunInfo& info, Span<const BudgetCaseResult> cases) noexcept;

// 결과를 JSON으로 directory/fileName에 쓴다(원자 교체). passed는 JudgeBudget 결과다(inline이면
// 판정 없음으로 쓴다). 오류: JSON 작성·파일 쓰기 오류(원인은 Error로 남긴다).
Result<void> WriteBudgetReport(Allocator& allocator, StringView directory, StringView fileName,
                               const BudgetRunInfo& info, const BudgetTargets& targets,
                               Span<const BudgetCaseResult> cases, bool passed) noexcept;

} // namespace rocks::ui::budget
