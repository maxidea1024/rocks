#pragma once

#include <Core/Text/StringView.h>
#include <UiFramework/Lists/ListViewStats.h>
#include <UiWindowHost/Window/FramePercentiles.h>
#include <UiWindowHost/Window/FrameStats.h>

namespace rocks::ui::budget {

// 장면의 CPU 목표(p95, ms)다(Docs/Design/UiToolkit 50.2절 "목표"). 0이면 그 값에 시간 목표가 없다
// (VirtualList는 횟수와 상대 시간으로 판정한다).
struct BudgetTargets {
    double gameUi = 0.0;
    double laneUi = 0.0;
};

// 경우 하나의 측정 결과다.
struct BudgetCaseResult {
    StringView name;
    // 측정 직전 장면 부분 나무를 따로 기록해 센 수와 장면이 기대하는 수(0이면 판정하지 않음)다.
    usize paintingElements = 0;
    usize expectedPaintingElements = 0;
    // 게임 lane 단계별(SlotWait 포함)과 UI CPU 합(SlotWait 제외) 백분위다.
    FramePercentiles stages[FrameStageCount]{};
    FramePercentiles gameUi{};
    // 렌더 lane UI CPU(UiLaneRender − 실행 잔여)와 실행 잔여(제출·present) 백분위다.
    FramePercentiles laneUi{};
    FramePercentiles laneResidual{};
    // VirtualList 경우만 참이다 — 아래 둘이 측정 범위의 횟수다.
    bool counted = false;
    ListViewStats listStats{};
    uint64 allocations = 0;
};

} // namespace rocks::ui::budget
