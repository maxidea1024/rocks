#include <TestSupport/Test.h>
#include <UiBudgetAnalysis/BudgetCpuLoad.h>

// 다른 프로세스 부하(Docs/Design/UiToolkit 50.6절 UB3c): 주입한 CPU 시간 누적값으로 몫·0 나눗셈·
// 자르기·한도를 본다(시간 무관).
using namespace rocks;
using namespace rocks::ui::budget;

namespace budget_cpu_load_tests_file {

namespace {

// 앞 시점의 누적값이다(0이 아닌 값 — 빼기만 쓰는지 본다).
constexpr uint64 CpuBaseBusy = 7000;
constexpr uint64 CpuBaseTotal = 9000;
constexpr uint64 CpuBaseProcess = 3000;
// 뒤 시점까지 기계 전체 시간이다.
constexpr uint64 CpuSpan = 1000;

platform::CpuTimes CpuBegin() noexcept {
    platform::CpuTimes times;
    times.systemBusy = CpuBaseBusy;
    times.systemTotal = CpuBaseTotal;
    times.process = CpuBaseProcess;
    return times;
}

platform::CpuTimes CpuEnd(uint64 busy, uint64 total, uint64 process) noexcept {
    platform::CpuTimes times;
    times.systemBusy = CpuBaseBusy + busy;
    times.systemTotal = CpuBaseTotal + total;
    times.process = CpuBaseProcess + process;
    return times;
}

} // namespace

// 기계 전체 바쁜 시간에서 이 프로세스 몫을 뺀 것을 전체 시간으로 나눈다.
TEST(UiBudgetAnalysis_CpuLoadIsTheShareOfOtherProcesses) {
    // 바쁜 400 중 이 프로세스 250 — 다른 프로세스 150 / 1000.
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(400, CpuSpan, 250)) == 0.15);
    // 이 프로세스만 바쁘면 0이다.
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(300, CpuSpan, 300)) == 0.0);
    // 모든 코어가 다른 프로세스로 바쁘면 1이다.
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(CpuSpan, CpuSpan, 0)) == 1.0);
}

// 갱신 단위보다 짧은 구간(전체 시간 그대로)은 0이고, 갱신 시점 차이로 벗어난 값은 0–1로 자른다.
TEST(UiBudgetAnalysis_CpuLoadClampsAndHandlesAnEmptySpan) {
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(0, 0, 0)) == 0.0);
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(100, 0, 0)) == 0.0);
    // 이 프로세스 값이 기계 바쁜 값보다 더 늘었다.
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(100, CpuSpan, 200)) == 0.0);
    // 바쁜 값이 전체 값보다 더 늘었다.
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(CpuSpan * 2, CpuSpan, 0)) == 1.0);
    // 뒤 누적값이 앞보다 작으면 그 차이는 0으로 본다.
    platform::CpuTimes end = CpuBegin();
    end.systemTotal += CpuSpan;
    end.systemBusy -= 1;
    CHECK(BudgetOtherCpuLoad(CpuBegin(), end) == 0.0);
}

// 한도는 10%다 — 한도와 같으면 넘지 않는다.
TEST(UiBudgetAnalysis_CpuLoadLimitIsTenPercent) {
    CHECK(BudgetOtherCpuLoadLimit == 0.10);
    CHECK(!(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(100, CpuSpan, 0)) > BudgetOtherCpuLoadLimit));
    CHECK(BudgetOtherCpuLoad(CpuBegin(), CpuEnd(101, CpuSpan, 0)) > BudgetOtherCpuLoadLimit);
}

} // namespace budget_cpu_load_tests_file
