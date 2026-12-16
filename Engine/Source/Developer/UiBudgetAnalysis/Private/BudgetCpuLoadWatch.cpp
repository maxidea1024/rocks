#include <Core/Assert.h>
#include <UiBudgetAnalysis/BudgetCpuLoad.h>
#include <UiBudgetAnalysis/BudgetCpuLoadWatch.h>

namespace rocks::ui::budget {

void BudgetCpuLoadWatch::Start(const platform::CpuTimes& times, uint64 nanoseconds) noexcept {
    started_ = true;
    start_ = times;
    last_ = times;
    startNanoseconds_ = nanoseconds;
    lastNanoseconds_ = nanoseconds;
    intervals_ = 0;
    peak_ = 0.0;
}

bool BudgetCpuLoadWatch::Started() const noexcept {
    return started_;
}

bool BudgetCpuLoadWatch::Due(uint64 nanoseconds) const noexcept {
    return started_ && nanoseconds - lastNanoseconds_ >= BudgetCpuLoadSampleNanoseconds;
}

void BudgetCpuLoadWatch::Sample(const platform::CpuTimes& times, uint64 nanoseconds) noexcept {
    ROCKS_ASSERT(started_);
    ROCKS_ASSERT(nanoseconds >= lastNanoseconds_);
    if (nanoseconds - lastNanoseconds_ >= BudgetCpuLoadSampleNanoseconds) {
        const double load = BudgetOtherCpuLoad(last_, times);
        peak_ = load > peak_ ? load : peak_;
        ++intervals_;
    }

    last_ = times;
    lastNanoseconds_ = nanoseconds;
}

BudgetCpuLoadSummary BudgetCpuLoadWatch::Finish(const platform::CpuTimes& times,
                                                uint64 nanoseconds) noexcept {
    Sample(times, nanoseconds);
    started_ = false;
    BudgetCpuLoadSummary summary;
    summary.average = BudgetOtherCpuLoad(start_, last_);
    summary.peak = intervals_ > 0 && peak_ > summary.average ? peak_ : summary.average;
    summary.intervals = intervals_;
    summary.windowNanoseconds = lastNanoseconds_ - startNanoseconds_;
    return summary;
}

bool BudgetCpuLoadExceedsLimit(const BudgetCpuLoadSummary& summary) noexcept {
    return summary.average > BudgetOtherCpuLoadLimit || summary.peak > BudgetOtherCpuLoadLimit;
}

} // namespace rocks::ui::budget
