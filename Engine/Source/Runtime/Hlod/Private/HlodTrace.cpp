#include "HlodTrace.h"

#include <TraceCapture/TraceCounter.h>

namespace rocks::detail {

namespace {

TraceCounter HlodShownCounter{"hlod.shown_actors", TraceCounterKind::Integer};
TraceCounter HlodHiddenCounter{"hlod.hidden_actors", TraceCounterKind::Integer};
TraceCounter HlodPreparingCounter{"hlod.preparing_actors", TraceCounterKind::Integer};
TraceCounter HlodHeldCounter{"hlod.held_cells", TraceCounterKind::Integer};
TraceCounter HlodTimeoutCounter{"hlod.timeouts", TraceCounterKind::Integer};
TraceCounter HlodLongestArrivalCounter{"hlod.longest_arrival_ms", TraceCounterKind::Integer};

constexpr uint64 TraceNanosecondsPerMillisecond = 1'000'000;

void AddHlodChange(TraceCounter& counter, uint64 previous, uint64 current) noexcept {
    if (previous != current) {
        counter.Add(static_cast<int64>(current) - static_cast<int64>(previous));
    }
}

} // namespace

void TraceHlodStats(const HlodStats& previous, const HlodStats& current) noexcept {
    AddHlodChange(HlodShownCounter, previous.shownActors, current.shownActors);
    AddHlodChange(HlodHiddenCounter, previous.hiddenActors, current.hiddenActors);
    AddHlodChange(HlodPreparingCounter, previous.preparingActors, current.preparingActors);
    AddHlodChange(HlodHeldCounter, previous.heldCells, current.heldCells);
    AddHlodChange(HlodTimeoutCounter, previous.arrivalTimeouts + previous.holdTimeouts,
                  current.arrivalTimeouts + current.holdTimeouts);
    AddHlodChange(HlodLongestArrivalCounter,
                  previous.longestArrivalNanoseconds / TraceNanosecondsPerMillisecond,
                  current.longestArrivalNanoseconds / TraceNanosecondsPerMillisecond);
}

} // namespace rocks::detail
