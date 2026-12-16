#pragma once

#include <Platform/Clock.h>

namespace rocks::ui::budget {

// 다른 프로세스 부하의 구간 최댓값을 내는 표본 간격이다(Docs/Design/UiToolkit 50.6절 UB3c). OS
// 값의 갱신 단위(보통 15.6 ms)보다 충분히 길다.
inline constexpr uint64 BudgetCpuLoadSampleNanoseconds = 250'000'000;

// 프레임 묶음 하나(데움·측정)의 다른 프로세스 부하 요약이다.
struct BudgetCpuLoadSummary {
    // 묶음 전체(Start부터 Finish까지)의 부하다(0–1).
    double average = 0.0;
    // 표본 간격을 채운 구간 가운데 최대 부하다. 채운 구간이 없거나 평균보다 작으면 평균이다(늘
    // average 이상).
    double peak = 0.0;
    // 표본 간격을 채운 구간 수다(0이면 peak는 평균이다).
    uint32 intervals = 0;
    // Start부터 Finish까지의 시간(ns)이다.
    uint64 windowNanoseconds = 0;
};

// 프레임 묶음 하나의 다른 프로세스 부하를 모은다(50.6절 UB3c). 시간과 CPU 시간은 부르는 쪽이 읽어
// 넘긴다(시험은 주입 값 — 시간에 기대지 않는다). 프레임 경계마다 Due로 간격이 지났는지 보고,
// 지났으면 CPU 시간을 읽어 Sample에 넘긴다(sleep 없음). 간격을 채운 구간만 최댓값에 넣는다 — 짧은
// 끝 구간은 OS 값의 갱신 단위에 흔들려 평균에만 들어간다.
//
// 사용 예:
//   BudgetCpuLoadWatch watch;
//   watch.Start(times, platform::MonotonicNanoseconds());
//   // 프레임마다:
//   const uint64 now = platform::MonotonicNanoseconds();
//   if (watch.Due(now) && platform::QueryCpuTimes(times) == platform::CpuTimesQuery::Ok) {
//       watch.Sample(times, now);
//   }
//   // 묶음 끝:
//   const BudgetCpuLoadSummary summary = watch.Finish(times, now);
//   if (BudgetCpuLoadExceedsLimit(summary)) { /* 측정 버림 */ }
//
// 수명: 값 객체다. Finish 뒤 다시 Start로 다음 묶음을 모은다. Start 없이 Sample·Finish를 부르는
// 것은 잘못된 사용이다(assert).
class ROCKS_UIBUDGETANALYSIS_API BudgetCpuLoadWatch {
public:
    // 묶음을 새로 시작한다. times는 platform::QueryCpuTimes로 읽은 값, nanoseconds는
    // platform::MonotonicNanoseconds 값이다. 앞 묶음의 값은 버린다.
    void Start(const platform::CpuTimes& times, uint64 nanoseconds) noexcept;

    // Start 뒤 Finish 전이면 참이다.
    bool Started() const noexcept;

    // 지난 표본에서 표본 간격 이상 지났으면 참이다(Start 전이면 거짓).
    bool Due(uint64 nanoseconds) const noexcept;

    // 지난 표본부터 이 표본까지를 한 구간으로 본다. 간격을 채웠으면 구간 부하를 최댓값에 넣고 구간
    // 수를 센다. 채우지 못했으면 표본 자리만 옮긴다(평균에만 들어간다). nanoseconds는 지난 표본
    // 이후여야 한다.
    void Sample(const platform::CpuTimes& times, uint64 nanoseconds) noexcept;

    // 끝 표본을 넣고(Sample과 같은 규칙) 묶음을 끝내 요약을 낸다. 뒤에 Started는 거짓이다.
    BudgetCpuLoadSummary Finish(const platform::CpuTimes& times, uint64 nanoseconds) noexcept;

private:
    bool started_ = false;
    platform::CpuTimes start_{};
    platform::CpuTimes last_{};
    uint64 startNanoseconds_ = 0;
    uint64 lastNanoseconds_ = 0;
    uint32 intervals_ = 0;
    double peak_ = 0.0;
};

// 평균이나 구간 최댓값이 BudgetOtherCpuLoadLimit보다 크면 참이다(그 묶음의 측정은 판정에 쓰지
// 않는다 — 한도와 같으면 넘지 않는다). 실패하지 않는다.
ROCKS_UIBUDGETANALYSIS_API bool
BudgetCpuLoadExceedsLimit(const BudgetCpuLoadSummary& summary) noexcept;

} // namespace rocks::ui::budget
