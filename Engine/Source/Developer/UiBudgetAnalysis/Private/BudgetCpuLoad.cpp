#include <UiBudgetAnalysis/BudgetCpuLoad.h>

namespace rocks::ui::budget {

namespace {

// 누적값 차이다(뒤 값이 앞보다 작으면 — OS 값의 갱신 시점 차이 — 0).
uint64 BudgetCpuDelta(uint64 begin, uint64 end) noexcept {
    return end > begin ? end - begin : 0;
}

} // namespace

double BudgetOtherCpuLoad(const platform::CpuTimes& begin, const platform::CpuTimes& end) noexcept {
    const uint64 total = BudgetCpuDelta(begin.systemTotal, end.systemTotal);
    if (total == 0) {
        return 0.0;
    }

    const uint64 busy = BudgetCpuDelta(begin.systemBusy, end.systemBusy);
    const uint64 own = BudgetCpuDelta(begin.process, end.process);
    if (busy <= own) {
        return 0.0;
    }

    const double load = static_cast<double>(busy - own) / static_cast<double>(total);
    return load < 1.0 ? load : 1.0;
}

} // namespace rocks::ui::budget
