#include <TestSupport/Test.h>
#include <UiBudgetAnalysis/BudgetCpuLoad.h>
#include <UiBudgetAnalysis/BudgetCpuLoadWatch.h>

// 다른 프로세스 부하 표본 규칙(Docs/Design/UiToolkit 50.6절 UB3c): 주입한 시간·CPU 시간으로 구간
// 경계·짧은 끝 구간·채운 구간 없음·한도 판정을 본다(시간 무관).
using namespace rocks;
using namespace rocks::ui::budget;

namespace budget_cpu_load_watch_tests_file {

namespace {

constexpr uint64 WatchInterval = BudgetCpuLoadSampleNanoseconds;
// 짧은 구간 길이다(간격의 1/25).
constexpr uint64 WatchShort = WatchInterval / 25;

// 누적값(기계 바쁨·기계 전체·이 프로세스)이다.
platform::CpuTimes WatchTimes(uint64 busy, uint64 total, uint64 process) noexcept {
    platform::CpuTimes times;
    times.systemBusy = busy;
    times.systemTotal = total;
    times.process = process;
    return times;
}

BudgetCpuLoadSummary WatchSummary(double average, double peak) noexcept {
    BudgetCpuLoadSummary summary;
    summary.average = average;
    summary.peak = peak;
    return summary;
}

} // namespace

// 간격을 정확히 채운 표본은 구간으로 세고, 1 ns 모자란 표본은 세지 않는다.
TEST(UiBudgetAnalysis_CpuLoadWatchCountsAnIntervalAtExactlyTheSamplePeriod) {
    BudgetCpuLoadWatch watch;
    CHECK(!watch.Started());
    CHECK(!watch.Due(WatchInterval));
    watch.Start(WatchTimes(0, 0, 0), 0);
    CHECK(watch.Started());
    CHECK(!watch.Due(WatchInterval - 1));
    CHECK(watch.Due(WatchInterval));
    // 첫 구간: 다른 프로세스 100 / 1000.
    watch.Sample(WatchTimes(100, 1000, 0), WatchInterval);
    CHECK(!watch.Due(WatchInterval * 2 - 1));
    // 둘째 구간은 1 ns 모자라다: 부하 0.3이지만 최댓값에 들어가지 않는다.
    watch.Sample(WatchTimes(400, 2000, 0), WatchInterval * 2 - 1);
    const BudgetCpuLoadSummary summary =
        watch.Finish(WatchTimes(400, 2000, 0), WatchInterval * 2 - 1);
    CHECK(!watch.Started());
    CHECK(summary.intervals == 1);
    CHECK(summary.average == 0.2);
    // 채운 구간 최대(0.1)가 평균보다 작아 최댓값은 평균이다.
    CHECK(summary.peak == 0.2);
    CHECK(summary.windowNanoseconds == WatchInterval * 2 - 1);
}

// 구간 부하는 지난 표본부터 잰다(처음부터가 아니다).
TEST(UiBudgetAnalysis_CpuLoadWatchMeasuresEachIntervalFromThePreviousSample) {
    BudgetCpuLoadWatch watch;
    watch.Start(WatchTimes(0, 0, 0), 0);
    watch.Sample(WatchTimes(0, 1000, 0), WatchInterval);
    // 둘째 구간만 다른 프로세스 200 / 1000(처음부터 재면 0.1).
    watch.Sample(WatchTimes(200, 2000, 0), WatchInterval * 2);
    const BudgetCpuLoadSummary summary =
        watch.Finish(WatchTimes(200, 2100, 0), WatchInterval * 2 + WatchShort);
    CHECK(summary.intervals == 2);
    CHECK(summary.peak == 0.2);
    CHECK(summary.average == BudgetOtherCpuLoad(WatchTimes(0, 0, 0), WatchTimes(200, 2100, 0)));
    CHECK(summary.windowNanoseconds == WatchInterval * 2 + WatchShort);
}

// 간격을 못 채운 끝 구간은 평균에만 들어간다(구간 최댓값에는 들어가지 않는다).
TEST(UiBudgetAnalysis_CpuLoadWatchKeepsAShortClosingIntervalOutOfThePeak) {
    BudgetCpuLoadWatch watch;
    watch.Start(WatchTimes(0, 0, 0), 0);
    watch.Sample(WatchTimes(0, 1000, 0), WatchInterval);
    // 끝 짧은 구간은 모든 코어가 다른 프로세스로 바쁘다(1.0).
    const BudgetCpuLoadSummary summary =
        watch.Finish(WatchTimes(40, 1040, 0), WatchInterval + WatchShort);
    CHECK(summary.intervals == 1);
    CHECK(summary.average == BudgetOtherCpuLoad(WatchTimes(0, 0, 0), WatchTimes(40, 1040, 0)));
    CHECK(summary.peak == summary.average);
    CHECK(!BudgetCpuLoadExceedsLimit(summary));
}

// 채운 구간이 없으면 최댓값은 평균이다.
TEST(UiBudgetAnalysis_CpuLoadWatchWithoutAFullIntervalUsesTheAverageAsPeak) {
    BudgetCpuLoadWatch watch;
    watch.Start(WatchTimes(500, 9000, 300), 0);
    // 이 프로세스 몫(100)을 뺀 다른 프로세스 50 / 1000.
    const BudgetCpuLoadSummary summary = watch.Finish(WatchTimes(650, 10000, 400), WatchShort);
    CHECK(summary.intervals == 0);
    CHECK(summary.average == 0.05);
    CHECK(summary.peak == 0.05);
    CHECK(summary.windowNanoseconds == WatchShort);
}

// 평균이 한도 안이어도 구간 최댓값이 넘으면 거절한다. 한도와 같으면 넘지 않는다.
TEST(UiBudgetAnalysis_CpuLoadWatchRejectsWhenOnlyThePeakExceedsTheLimit) {
    CHECK(BudgetCpuLoadExceedsLimit(WatchSummary(0.05, 0.2)));
    CHECK(BudgetCpuLoadExceedsLimit(WatchSummary(0.11, 0.11)));
    CHECK(!BudgetCpuLoadExceedsLimit(WatchSummary(0.10, 0.10)));
    CHECK(!BudgetCpuLoadExceedsLimit(WatchSummary(0.0, 0.0)));
    // 첫 구간에 몰린 빌드(0.4)를 뒤의 조용한 구간 셋이 평균 0.1로 묽힌다.
    BudgetCpuLoadWatch watch;
    watch.Start(WatchTimes(0, 0, 0), 0);
    watch.Sample(WatchTimes(400, 1000, 0), WatchInterval);
    watch.Sample(WatchTimes(400, 2000, 0), WatchInterval * 2);
    watch.Sample(WatchTimes(400, 3000, 0), WatchInterval * 3);
    const BudgetCpuLoadSummary summary = watch.Finish(WatchTimes(400, 4000, 0), WatchInterval * 4);
    CHECK(summary.intervals == 4);
    CHECK(summary.average == 0.1);
    CHECK(summary.peak == 0.4);
    CHECK(BudgetCpuLoadExceedsLimit(summary));
}

// Finish 뒤 다시 Start하면 앞 묶음의 구간 수·최댓값을 버린다.
TEST(UiBudgetAnalysis_CpuLoadWatchRestartsCleanAfterFinish) {
    BudgetCpuLoadWatch watch;
    watch.Start(WatchTimes(0, 0, 0), 0);
    watch.Sample(WatchTimes(900, 1000, 0), WatchInterval);
    (void)watch.Finish(WatchTimes(900, 1000, 0), WatchInterval);
    CHECK(!watch.Due(WatchInterval * 4));
    watch.Start(WatchTimes(900, 1000, 0), WatchInterval * 4);
    const BudgetCpuLoadSummary summary =
        watch.Finish(WatchTimes(900, 2000, 0), WatchInterval * 4 + WatchShort);
    CHECK(summary.intervals == 0);
    CHECK(summary.average == 0.0);
    CHECK(summary.peak == 0.0);
    CHECK(summary.windowNanoseconds == WatchShort);
}

} // namespace budget_cpu_load_watch_tests_file
