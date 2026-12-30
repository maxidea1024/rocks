#include <WorldStreaming/StreamingPerformance.h>

namespace rocks {

namespace {

// 기준의 이 배수보다 가까우면 Slow다(UE GSlowStreamingWarningFactor).
constexpr double SlowStreamingWarningFactor = 2.0;

StreamingPerformance RateOf(double ratio, double limit) noexcept {
    if (ratio <= 0.0) {
        return StreamingPerformance::Immediate;
    }

    if (ratio < limit) {
        return StreamingPerformance::Critical;
    }

    return ratio < limit * SlowStreamingWarningFactor ? StreamingPerformance::Slow
                                                      : StreamingPerformance::Good;
}

} // namespace

StreamingPerformanceRating RateStreamingCell(const StreamingCellInfo& cell,
                                             const StreamingCellDemand& demand,
                                             const StreamingPerformanceLimits& limits) noexcept {
    const StreamingPerformance blocking = cell.blockOnSlowStreaming
                                              ? RateOf(demand.blockingRatio, limits.blockRatio)
                                              : StreamingPerformance::Good;
    const StreamingPerformance any = RateOf(demand.ratio, limits.slowRatio);
    if (blocking < any) {
        return {any, false};
    }

    return {blocking, blocking >= StreamingPerformance::Critical};
}

} // namespace rocks
