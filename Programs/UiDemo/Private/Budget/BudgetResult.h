#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <UiBudgetAnalysis/BudgetGpuFrames.h>
#include <UiFramework/Lists/ListViewStats.h>
#include <UiFramework/Statistics/UiFrameStatistics.h>
#include <UiWindowHost/Window/FramePercentiles.h>
#include <UiWindowHost/Window/FrameStats.h>

namespace rocks::ui::budget {

// 장면의 목표(p95, ms)다(Docs/Design/UiToolkit 50.2절 "목표"). 0이면 그 값에 시간 목표가 없다
// (VirtualList는 횟수와 상대 시간으로 판정한다).
struct BudgetTargets {
    double gameUi = 0.0;
    double laneUi = 0.0;
    double gpu = 0.0;
};

// 경우 하나가 결과에 남기는 pass별 GPU 시간의 수 상한이다(UI 그래프의 pass 이름 수보다 넉넉하다 —
// 넘으면 측정 Error).
inline constexpr usize BudgetMaxGpuPasses = 16;

// pass 이름 하나의 GPU 시간 p95(ms)다. name은 실행기가 읽은 TraceModel의 이름 표를 가리킨다(결과를
// 쓸 때까지 그 모델이 산다).
struct BudgetGpuPass {
    StringView name;
    double p95 = 0.0;
};

// 측정 프레임의 UI 통계를 모은 것이다(Docs/Design/UiToolkit 53.10.4절 9항 — 참고 값, 판정에는 쓰지
// 않는다).
struct BudgetUiStatistics {
    uint64 frames = 0;
    uint64 totals[UiStatisticCount]{};
    uint64 maximums[UiStatisticCount]{};

    void Add(const UiFrameStatistics& frame) noexcept {
        ++frames;
        for (usize index = 0; index < UiStatisticCount; ++index) {
            totals[index] += frame.values[index];
            maximums[index] = math::Max(maximums[index], frame.values[index]);
        }
    }

    double Average(usize index) const noexcept {
        return frames == 0 ? 0.0 : static_cast<double>(totals[index]) / static_cast<double>(frames);
    }
};

// 경우 하나의 측정 결과다.
struct BudgetCaseResult {
    StringView name;
    // 측정 직전 장면 부분 나무를 따로 기록해 센 수와 장면이 기대하는 수(0이면 판정하지 않음)다.
    usize paintingElements = 0;
    usize expectedPaintingElements = 0;
    // 게임 lane 단계별(SlotWait 포함), 장면 모델 갱신(ModelUpdate), UI CPU 합(단계 합에서
    // SlotWait을 빼고 ModelUpdate를 더한 값) 백분위다.
    FramePercentiles stages[FrameStageCount]{};
    FramePercentiles modelUpdate{};
    FramePercentiles gameUi{};
    // 렌더 lane UI CPU(UiLaneRender − 실행 잔여), 짓기(UiLaneBuild 합), 실행 잔여(제출·present·
    // 획득) 백분위다.
    FramePercentiles laneUi{};
    FramePercentiles laneBuild{};
    FramePercentiles laneResidual{};
    // 측정 프레임의 렌더 lane 프레임 번호 범위다(LaneUiRenderer::LastFrameNumber 앞뒤).
    BudgetFrameRange frames{};
    // GPU 바쁜 시간(깊이 0 pass 합 — 판정 값)과 GPU 프레임 간격(참고) 백분위다.
    FramePercentiles gpuBusy{};
    FramePercentiles gpuSpan{};
    // pass 이름별 GPU p95다(처음 나온 순서 — gpuPassCount개).
    BudgetGpuPass gpuPasses[BudgetMaxGpuPasses]{};
    usize gpuPassCount = 0;
    // 렌더 lane 프레임당 장치 기록 수 K(평균)와 측정 중 버린 timestamp 구간 수다(50.2절 "timestamp
    // 칸").
    double recordingsPerFrame = 0.0;
    uint64 timestampInvalid = 0;
    // 장면 데움(BudgetWarmupFrames) 뒤 데움이 최소 길이가 될 때까지 더 돈 빈 프레임 수다(장면 갱신
    // 없음 — 50.6절 UB3c). 부하를 읽지 못하는 플랫폼이면 0이다.
    uint64 warmupIdleFrames = 0;
    // 측정 프레임 동안 다른 프로세스 부하(0–1) 평균·구간 최댓값, 표본 간격을 채운 구간 수(0이면
    // 최댓값은 평균)와 창 길이(ms)다(50.6절 UB3c). 이 플랫폼에서 읽지 못하면(Unsupported)
    // cpuLoadKnown이 거짓이고 결과 JSON은 null이다.
    bool cpuLoadKnown = false;
    double otherCpuLoad = 0.0;
    double otherCpuLoadPeak = 0.0;
    uint32 otherCpuLoadIntervals = 0;
    double otherCpuLoadWindowMilliseconds = 0.0;
    BudgetUiStatistics ui{};
    // VirtualList 경우만 참이다 — 아래 둘이 측정 범위의 횟수다.
    bool counted = false;
    ListViewStats listStats{};
    uint64 allocations = 0;
};

} // namespace rocks::ui::budget
