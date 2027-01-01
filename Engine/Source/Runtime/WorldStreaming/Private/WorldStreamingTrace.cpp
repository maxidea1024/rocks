#include "WorldStreamingTrace.h"

namespace rocks::detail {

TraceCounter LoadingCellsCounter{"world_streaming.loading_cells", TraceCounterKind::Integer};
TraceCounter LoadedCellsCounter{"world_streaming.loaded_cells", TraceCounterKind::Integer};
TraceCounter ActivatedCellsCounter{"world_streaming.activated_cells", TraceCounterKind::Integer};
TraceCounter FailedCellsCounter{"world_streaming.failed_cells", TraceCounterKind::Integer};
TraceCounter HeldCellsCounter{"world_streaming.held_cells", TraceCounterKind::Integer};

namespace {

constexpr uint64 NanosecondsPerMicrosecond = 1000;

TraceCounter ReusedSelections{"world_streaming.reused_selections", TraceCounterKind::Integer};
TraceCounter AdoptMicroseconds{"world_streaming.adopt_us", TraceCounterKind::Integer};

void AddChange(TraceCounter& counter, uint32 previous, uint32 current) noexcept {
    if (previous != current) {
        counter.Add(static_cast<int64>(current) - static_cast<int64>(previous));
    }
}

} // namespace

void TraceStreamingCellCounts(const StreamingCellCounts& previous,
                              const StreamingCellCounts& current) noexcept {
    AddChange(LoadingCellsCounter, previous.loading, current.loading);
    AddChange(LoadedCellsCounter, previous.loaded, current.loaded);
    AddChange(ActivatedCellsCounter, previous.activated, current.activated);
    AddChange(FailedCellsCounter, previous.failed, current.failed);
    AddChange(HeldCellsCounter, previous.held, current.held);
}

void TraceReusedSelection() noexcept {
    ReusedSelections.Add(1);
}

void TraceCellAdoption(uint64 nanoseconds) noexcept {
    AdoptMicroseconds.Set(static_cast<int64>(nanoseconds / NanosecondsPerMicrosecond));
}

} // namespace rocks::detail
