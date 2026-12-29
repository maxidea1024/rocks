#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetLoad/NetLoadSummary.h>

namespace rocks::net {
namespace {

constexpr double LoadNsPerMs = 1e6;
constexpr double LoadBytesPerMiB = 1024.0 * 1024.0;

double InMiB(uint64 bytes) noexcept {
    return static_cast<double>(bytes) / LoadBytesPerMiB;
}

double MedianOf(Span<double> values) noexcept {
    algo::Sort(values);
    return values[values.Size() / 2];
}

// 결과마다 pick이 고르는 값의 가운데 것이다.
template <class Pick>
double MedianBy(Span<const NetLoadSummary> runs, Pick&& pick) noexcept {
    double values[NetLoadMaxRuns];
    for (usize run = 0; run < runs.Size(); ++run) {
        values[run] = pick(runs[run]);
    }

    return MedianOf(Span<double>(values, runs.Size()));
}

template <class Pick>
double MostBy(Span<const NetLoadSummary> runs, Pick&& pick) noexcept {
    double most = 0.0;
    for (const NetLoadSummary& run : runs) {
        most = math::Max(most, pick(run));
    }

    return most;
}

template <class Pick>
NetLoadSpread SpreadBy(Span<const NetLoadSummary> runs, Pick&& pick) noexcept {
    using Summary = NetLoadSummary;
    NetLoadSpread spread;
    spread.mean = MedianBy(runs, [&](const Summary& run) noexcept { return pick(run).mean; });
    spread.median = MedianBy(runs, [&](const Summary& run) noexcept { return pick(run).median; });
    spread.p99 = MedianBy(runs, [&](const Summary& run) noexcept { return pick(run).p99; });
    spread.most = MedianBy(runs, [&](const Summary& run) noexcept { return pick(run).most; });
    return spread;
}

} // namespace

NetLoadSpread SpreadOf(Span<double> values) noexcept {
    NetLoadSpread spread;
    if (values.IsEmpty()) {
        return spread;
    }

    spread.median = MedianOf(values);
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }

    const usize count = values.Size();
    spread.mean = sum / static_cast<double>(count);
    spread.p99 = values[(count * 99 + 99) / 100 - 1];
    spread.most = values[count - 1];
    return spread;
}

Result<NetLoadSummary> TrySummarize(const NetLoadDesc& desc, const NetLoadReport& report) noexcept {
    SystemAllocator allocator;
    Array<double> values(allocator);
    if (auto sized = values.TryResize(report.ticks.Size()); !sized) {
        return Result<NetLoadSummary>::Failure(sized.Error());
    }

    const auto spreadOf = [&](auto&& read) noexcept {
        for (usize index = 0; index < values.Size(); ++index) {
            values[index] = static_cast<double>(read(report.ticks[index])) / LoadNsPerMs;
        }

        return SpreadOf(values.View());
    };
    NetLoadSummary summary;
    summary.network =
        spreadOf([](const NetLoadTick& tick) noexcept { return tick.network.TotalNs(); });
    summary.longest =
        spreadOf([](const NetLoadTick& tick) noexcept { return tick.network.longestConnectionNs; });
    summary.frame = spreadOf([](const NetLoadTick& tick) noexcept { return tick.frameNs; });
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        summary.stages[stage] = spreadOf(
            [&](const NetLoadTick& tick) noexcept { return tick.network.elapsedNs[stage]; });
    }

    const double tickNs = 1e9 / static_cast<double>(desc.tickRate);
    for (const NetLoadTick& tick : report.ticks) {
        summary.faults.allocations += static_cast<double>(tick.network.allocations);
        summary.faults.networkOverruns +=
            static_cast<double>(tick.network.TotalNs()) > tickNs ? 1.0 : 0.0;
        summary.faults.frameOverruns += static_cast<double>(tick.frameNs) > tickNs ? 1.0 : 0.0;
        // 패킷을 하나도 쓰지 않은 연결도 0보다는 오래 걸린다.
        summary.isDetailed = summary.isDetailed || tick.network.longestConnectionNs != 0;
    }

    const NetLoadTotals& totals = report.totals;
    summary.faults.starved = static_cast<double>(totals.mostStarved);
    summary.totalMiB = InMiB(totals.totalBytes);
    summary.storeMiB = InMiB(totals.storeBytes);
    summary.objectMiB = InMiB(totals.objectBytes);
    summary.connectionMiB = InMiB(totals.connectionBytes);
    summary.meanScope = totals.meanScope;
    summary.pending = static_cast<double>(totals.mostPending);
    const double seconds = static_cast<double>(totals.connectionTicks) / desc.tickRate;
    summary.bytesPerSecond = seconds > 0.0 ? static_cast<double>(totals.sentBytes) / seconds : 0.0;
    return Result<NetLoadSummary>::Success(summary);
}

NetLoadSummary CombineRuns(Span<const NetLoadSummary> runs) noexcept {
    ROCKS_ASSERT(!runs.IsEmpty() && runs.Size() <= NetLoadMaxRuns);
    using Summary = NetLoadSummary;
    Summary all;
    all.network = SpreadBy(runs, [](const Summary& run) noexcept { return run.network; });
    all.longest = SpreadBy(runs, [](const Summary& run) noexcept { return run.longest; });
    all.frame = SpreadBy(runs, [](const Summary& run) noexcept { return run.frame; });
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        all.stages[stage] =
            SpreadBy(runs, [&](const Summary& run) noexcept { return run.stages[stage]; });
    }

    constexpr double Summary::* Values[] = {
        &Summary::totalMiB,       &Summary::storeMiB,  &Summary::objectMiB, &Summary::connectionMiB,
        &Summary::bytesPerSecond, &Summary::meanScope, &Summary::pending,
    };
    for (double Summary::* value : Values) {
        all.*value = MedianBy(runs, [&](const Summary& run) noexcept { return run.*value; });
    }

    constexpr double NetLoadFaults::* Faults[] = {
        &NetLoadFaults::allocations,
        &NetLoadFaults::networkOverruns,
        &NetLoadFaults::frameOverruns,
        &NetLoadFaults::starved,
    };
    for (double NetLoadFaults::* fault : Faults) {
        all.faults.*fault =
            MostBy(runs, [&](const Summary& run) noexcept { return run.faults.*fault; });
    }

    all.isDetailed = true;
    for (const Summary& run : runs) {
        all.isDetailed = all.isDetailed && run.isDetailed;
    }

    return all;
}

NetLoadGoal JudgeSteady(const NetLoadSummary& summary) noexcept {
    const NetLoadFaults& faults = summary.faults;
    const bool hasFault = faults.allocations != 0.0 || faults.networkOverruns != 0.0 ||
                          faults.frameOverruns != 0.0 || faults.starved != 0.0;
    if (summary.network.p99 > NetLoadGoalMs || summary.totalMiB > NetLoadGoalMiB || hasFault) {
        return NetLoadGoal::NotMet;
    }

    return summary.isDetailed ? NetLoadGoal::Met : NetLoadGoal::NotMeasured;
}

} // namespace rocks::net
