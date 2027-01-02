#include "StreamingCellTable.h"
#include "WorldStreamingTrace.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Platform/Clock.h>
#include <TraceCapture/TraceCpuScope.h>
#include <TraceCapture/TraceMark.h>
#include <World/Streaming/StreamingSourcePriority.h>

namespace rocks::detail {

namespace {

constexpr LogCategory LogStreamingCells{"WorldStreaming"};

} // namespace

StreamingCellTable::StreamingCellTable(Allocator& allocator, WorldStreamingStats& stats) noexcept
    : stats_(stats), cells_(allocator), tracked_(allocator), prepared_(allocator) {
}

Result<void> StreamingCellTable::Start(StreamingCellSource& source,
                                       Span<const StreamingCellInfo> cells) noexcept {
    cells_.Clear();
    // 뒤의 진행이 할당에 실패하지 않게 먼저 확보한다.
    if (auto reserved = tracked_.TryReserve(cells.Size()); !reserved) {
        return reserved;
    }

    if (auto sized = cells_.TryResize(cells.Size()); !sized) {
        return sized;
    }

    source_ = &source;
    infos_ = cells;
    return Result<void>::Success();
}

void StreamingCellTable::Abandon() noexcept {
    for (const uint32 cell : tracked_) {
        if (cells_[cell].state == StreamingCellState::Loading) {
            source_->CancelPrepare(cell);
            ++stats_.cancelledPrepares;
        }
    }

    stats_.droppedCells += prepared_.Size();
    prepared_.Clear();
    tracked_.Clear();
    cells_.Clear();
    infos_ = {};
    loading_ = 0;
    source_ = nullptr;
    ReportCounts();
}

void StreamingCellTable::Stop(World& world) noexcept {
    for (const uint32 cell : tracked_) {
        if (cells_[cell].state == StreamingCellState::Activated) {
            RemoveLevel(world, cell);
        }
    }

    // 다음 맵이 같은 레벨일 수 있다. 옛 Level이 다 정리된 뒤에 편입한다.
    earlierLevels_ = true;
    Abandon();
}

LoadPriority StreamingCellTable::PriorityOf(const StreamingCellDemand& demand) noexcept {
    if (demand.target != StreamingCellTarget::Activated) {
        return LoadPriority::Low;
    }

    return demand.sourcePriority <= StreamingSourcePriority::High ? LoadPriority::High
                                                                  : LoadPriority::Normal;
}

void StreamingCellTable::Fail(uint32 cell, ErrorCode error, const char* step) noexcept {
    cells_[cell].state = StreamingCellState::Failed;
    cells_[cell].error = error;
    ++stats_.failedCells;
    Log::Error(LogStreamingCells, "Streaming cell {Cell} could not be {Step}: {Error}",
               infos_[cell].name.View(), step, ErrorCodeName(error));
}

void StreamingCellTable::StartCell(uint32 cell, LoadPriority priority) noexcept {
    if (!cells_[cell].tracked) {
        // Start가 자리를 확보했다.
        (void)tracked_.TryPushBack(cell);
        cells_[cell].tracked = true;
    }

    if (auto started = source_->StartPrepare(cell, priority); !started) {
        Fail(cell, started.Error(), "loaded");
        return;
    }

    cells_[cell].state = StreamingCellState::Loading;
    ++loading_;
    ++stats_.startedPrepares;
    ROCKS_TRACE_MARK("Streaming cell {} starts loading", infos_[cell].name.View());
}

void StreamingCellTable::DropPrepared(uint32 cell) noexcept {
    if (cells_[cell].state == StreamingCellState::Loading) {
        source_->CancelPrepare(cell);
        --loading_;
        ++stats_.cancelledPrepares;
    } else {
        for (usize index = 0; index < prepared_.Size(); ++index) {
            if (prepared_[index].cell == cell) {
                (void)prepared_.TryRemoveAt(index);
                break;
            }
        }

        ++stats_.droppedCells;
    }

    cells_[cell].state = StreamingCellState::Unloaded;
}

bool StreamingCellTable::DropAllPrepared() noexcept {
    bool dropped = false;
    // 빈 상태가 된 셀은 다음 Release가 tracked_에서 뺀다.
    for (const uint32 cell : tracked_) {
        if (cells_[cell].state == StreamingCellState::Loading ||
            cells_[cell].state == StreamingCellState::Loaded) {
            // 끝난 결과를 공급자가 아직 쥐고 있을 수 있어 준비 중인 셀도 센다.
            DropPrepared(cell);
            dropped = true;
        } else if (cells_[cell].state == StreamingCellState::Failed) {
            cells_[cell].state = StreamingCellState::Unloaded;
            cells_[cell].error = ErrorCode::None;
        }
    }

    return dropped;
}

void StreamingCellTable::RemoveLevel(World& world, uint32 cell) noexcept {
    // 알림이 이 셀을 밖에서 내린 것으로 보지 않게 먼저 적는다.
    const ObjectHandle level = cells_[cell].level;
    cells_[cell].level = {};
    cells_[cell].leaving = level;
    cells_[cell].reload = false;
    cells_[cell].held = false;
    cells_[cell].state = StreamingCellState::Unloaded;
    ++stats_.deactivatedCells;
    ROCKS_TRACE_MARK("Streaming cell {} is removed", infos_[cell].name.View());
    if (auto destroyed = world.DestroyLevel(level); !destroyed) {
        Log::Error(LogStreamingCells, "Streaming cell {Cell} could not be removed: {Error}",
                   infos_[cell].name.View(), ErrorCodeName(destroyed.Error()));
    }
}

void StreamingCellTable::Release(World& world, const StreamingCellSelection& wanted,
                                 IStreamingCellHold* hold) noexcept {
    for (usize index = 0; index < tracked_.Size();) {
        const uint32 cell = tracked_[index];
        const StreamingCellDemand& demand = wanted.Demands()[cell];
        const StreamingCellState state = cells_[cell].state;
        cells_[cell].held = hold != nullptr && state == StreamingCellState::Activated &&
                            demand.target != StreamingCellTarget::Activated &&
                            !cells_[cell].reload && hold->ShouldHold(world, cell);
        if (cells_[cell].held) {
            ++index;
            continue;
        }

        if (demand.target == StreamingCellTarget::Unloaded) {
            if (state == StreamingCellState::Loading || state == StreamingCellState::Loaded) {
                DropPrepared(cell);
            } else if (state == StreamingCellState::Activated) {
                RemoveLevel(world, cell);
            } else {
                cells_[cell].state = StreamingCellState::Unloaded;
                cells_[cell].error = ErrorCode::None;
            }
        } else if (state == StreamingCellState::Activated &&
                   (demand.target == StreamingCellTarget::Loaded || cells_[cell].reload)) {
            // 편입한 Actor는 되돌릴 수 없어 새로 준비한다. 옛 Level이 에셋을 쥔 동안 먼저 걸어야
            // 에셋을 다시 읽지 않는다. 다시 올리는 셀은 옛 Level이 정리된 뒤에 편입한다.
            StartCell(cell, PriorityOf(demand));
            const StreamingCellState next = cells_[cell].state;
            RemoveLevel(world, cell);
            cells_[cell].state = next;
        }

        if (cells_[cell].state == StreamingCellState::Unloaded) {
            cells_[cell].tracked = false;
            (void)tracked_.TryRemoveAtSwap(index);
            continue;
        }

        ++index;
    }
}

void StreamingCellTable::Prepare(const StreamingCellSelection& wanted, uint32 maxLoading) noexcept {
    for (const uint32 cell : wanted.Order()) {
        if (maxLoading != 0 && loading_ >= maxLoading) {
            return;
        }

        if (cells_[cell].state == StreamingCellState::Unloaded) {
            StartCell(cell, PriorityOf(wanted.Demands()[cell]));
        }
    }
}

void StreamingCellTable::UpdatePriorities(const StreamingCellSelection& wanted) noexcept {
    for (const uint32 cell : tracked_) {
        if (cells_[cell].state == StreamingCellState::Loading) {
            source_->SetPreparePriority(cell, PriorityOf(wanted.Demands()[cell]));
        }
    }
}

void StreamingCellTable::Collect() noexcept {
    if (loading_ == 0) {
        return;
    }

    for (const uint32 cell : tracked_) {
        if (cells_[cell].state == StreamingCellState::Loading) {
            (void)TakeCell(cell);
        }
    }
}

bool StreamingCellTable::TakeCell(uint32 cell) noexcept {
    auto result = Result<PreparedLevel>::Failure(ErrorCode::NotReady);
    if (!source_->TakePrepared(cell, result)) {
        return false;
    }

    --loading_;
    if (result && result.Value().StreamingCell() != static_cast<int32>(cell)) {
        result = Result<PreparedLevel>::Failure(ErrorCode::InvalidArgument);
    }

    if (!result) {
        Fail(cell, result.Error(), "loaded");
        return true;
    }

    if (auto kept = prepared_.TryEmplaceBack(cell, Move(result.Value())); !kept) {
        Fail(cell, kept.Error(), "loaded");
        return true;
    }

    cells_[cell].state = StreamingCellState::Loaded;
    ROCKS_TRACE_MARK("Streaming cell {} is loaded", infos_[cell].name.View());
    return true;
}

bool StreamingCellTable::WaitsForOldLevel(World& world, uint32 cell) noexcept {
    if (earlierLevels_) {
        bool found = false;
        world.ForEachLevel([&](ObjectHandle level) noexcept {
            const auto streamed = world.GetLevelStreamingCell(level);
            const auto leaving = world.IsLevelPendingDestroy(level);
            if (!streamed || streamed.Value() == NoStreamingCell || !leaving || !leaving.Value()) {
                return;
            }

            // 이 맵이 내린 셀은 앞 맵의 것이 아니다. 그 셀만 아래에서 기다린다.
            const usize number = static_cast<usize>(streamed.Value());
            found = found || number >= cells_.Size() || cells_[number].leaving != level;
        });
        if (found) {
            return true;
        }

        earlierLevels_ = false;
    }

    if (cells_[cell].leaving.IsNull()) {
        return false;
    }

    if (world.HasLevel(cells_[cell].leaving)) {
        return true;
    }

    cells_[cell].leaving = {};
    return false;
}

bool StreamingCellTable::HasAdoptable(World& world, const StreamingCellSelection& wanted) noexcept {
    for (const PreparedCell& prepared : prepared_) {
        if (wanted.Demands()[prepared.cell].target == StreamingCellTarget::Activated &&
            !WaitsForOldLevel(world, prepared.cell)) {
            return true;
        }
    }

    return false;
}

void StreamingCellTable::AdoptCell(World& world, uint32 cell) noexcept {
    usize index = 0;
    while (prepared_[index].cell != cell) {
        ++index;
    }

    ROCKS_TRACE_CPU_SCOPE("WorldStreaming.AdoptCell");
    PreparedLevel prepared = Move(prepared_[index].level);
    (void)prepared_.TryRemoveAt(index);
    adopting_ = cell;
    const uint64 started = platform::MonotonicNanoseconds();
    auto adopted = AdoptPreparedLevel(world, Move(prepared));
    adoptNanoseconds_ += platform::MonotonicNanoseconds() - started;
    adopting_ = NoCell;
    if (!adopted) {
        if (!cells_[cell].level.IsNull()) {
            RemoveLevel(world, cell);
        }

        Fail(cell, adopted.Error(), "added to the world");
        return;
    }

    ++stats_.activatedCells;
    ROCKS_TRACE_MARK("Streaming cell {} is activated", infos_[cell].name.View());
}

void StreamingCellTable::Adopt(World& world, const StreamingCellSelection& wanted,
                               const AdoptBudget& budget, const bool& cancelled) noexcept {
    if (prepared_.IsEmpty()) {
        return;
    }

    const uint64 started = budget.limited ? budget.clock(budget.clockContext) : 0;
    bool first = true;
    for (const uint32 cell : wanted.Order()) {
        if (cancelled || wanted.Demands()[cell].target != StreamingCellTarget::Activated) {
            return;
        }

        if (cells_[cell].state != StreamingCellState::Loaded || WaitsForOldLevel(world, cell)) {
            continue;
        }

        if (!first && budget.limited &&
            budget.clock(budget.clockContext) - started >= budget.nanoseconds) {
            ++stats_.adoptBudgetStops;
            return;
        }

        AdoptCell(world, cell);
        first = false;
    }
}

void StreamingCellTable::FinishCell(uint32 cell) noexcept {
    if (auto finished = source_->FinishPrepare(cell); !finished) {
        // 준비는 걸린 채 다음 프레임에 이어진다.
        Log::Error(LogStreamingCells, "Streaming cell {Cell} could not be waited for: {Error}",
                   infos_[cell].name.View(), ErrorCodeName(finished.Error()));
        return;
    }

    if (!TakeCell(cell)) {
        source_->CancelPrepare(cell);
        --loading_;
        Fail(cell, ErrorCode::NotReady, "loaded");
    }
}

bool StreamingCellTable::Block(World& world, const StreamingCellSelection& wanted,
                               StreamingBlockScope scope, bool& canSettle,
                               const bool& cancelled) noexcept {
    const auto waits = [this, scope](uint32 cell) noexcept {
        return scope == StreamingBlockScope::AllCells || infos_[cell].blockOnSlowStreaming;
    };
    // 읽기가 겹치게 모두 건 다음 차례로 끝낸다.
    for (const uint32 cell : wanted.Order()) {
        if (!waits(cell)) {
            continue;
        }

        if (cells_[cell].state == StreamingCellState::Unloaded) {
            StartCell(cell, LoadPriority::Critical);
        } else if (cells_[cell].state == StreamingCellState::Loading) {
            source_->SetPreparePriority(cell, LoadPriority::Critical);
        }
    }

    bool settle = false;
    for (const uint32 cell : wanted.Order()) {
        if (!waits(cell)) {
            continue;
        }

        if (cells_[cell].state == StreamingCellState::Loading) {
            FinishCell(cell);
        }

        settle = settle || (cells_[cell].state == StreamingCellState::Loaded &&
                            wanted.Demands()[cell].target == StreamingCellTarget::Activated &&
                            WaitsForOldLevel(world, cell));
    }

    settle = settle && canSettle;
    if (settle) {
        // World Tick 밖이라 옛 Level이 저절로 정리되지 않는다. 한 번 실패하면 이번 기다리기에서는
        // 다시 하지 않고, 남은 셀은 다음 프레임에 들어온다.
        if (auto settled = world.Settle(); !settled) {
            canSettle = false;
            settle = false;
            Log::Error(LogStreamingCells,
                       "Streaming cells wait for the next frame because {World} could not clean "
                       "up their old levels: {Error}",
                       world.Name(), ErrorCodeName(settled.Error()));
        }
    }

    bool changed = settle;
    for (const uint32 cell : wanted.Order()) {
        if (cancelled || wanted.Demands()[cell].target != StreamingCellTarget::Activated) {
            break;
        }

        if (waits(cell) && cells_[cell].state == StreamingCellState::Loaded &&
            !WaitsForOldLevel(world, cell)) {
            AdoptCell(world, cell);
            changed = true;
        }
    }

    return changed;
}

StreamingPerformanceRating
StreamingCellTable::Rate(const StreamingCellSelection& wanted,
                         const StreamingPerformanceLimits& limits) const noexcept {
    StreamingPerformanceRating worst;
    for (const uint32 cell : wanted.Order()) {
        const StreamingCellDemand& demand = wanted.Demands()[cell];
        if (demand.target != StreamingCellTarget::Activated) {
            break;
        }

        if (cells_[cell].state == StreamingCellState::Activated ||
            cells_[cell].state == StreamingCellState::Failed) {
            continue;
        }

        const StreamingPerformanceRating rating = RateStreamingCell(infos_[cell], demand, limits);
        worst.blocks = worst.blocks || rating.blocks;
        if (worst.performance < rating.performance) {
            worst.performance = rating.performance;
        }
    }

    return worst;
}

bool StreamingCellTable::RequestReload(ObjectHandle level) noexcept {
    for (const uint32 cell : tracked_) {
        if (cells_[cell].state == StreamingCellState::Activated && cells_[cell].level == level) {
            cells_[cell].reload = true;
            return true;
        }
    }

    return false;
}

void StreamingCellTable::OnLevelChanged(World& world, ObjectHandle level,
                                        LevelChange change) noexcept {
    const auto streamed = world.GetLevelStreamingCell(level);
    if (!streamed || streamed.Value() == NoStreamingCell ||
        static_cast<usize>(streamed.Value()) >= cells_.Size()) {
        return;
    }

    const uint32 number = static_cast<uint32>(streamed.Value());
    Cell& cell = cells_[number];
    if (change == LevelChange::Adopted) {
        // 게임 코드가 직접 편입한 셀 Level은 다루지 않는다.
        if (number == adopting_) {
            cell.level = level;
            cell.state = StreamingCellState::Activated;
        }
    } else if (change == LevelChange::Removing && cell.level == level) {
        // 게임 코드가 셀 Level을 직접 내렸다. 아직 바라면 다시 읽는다.
        cell.level = {};
        cell.leaving = level;
        cell.reload = false;
        cell.held = false;
        cell.state = StreamingCellState::Unloaded;
        ++stats_.deactivatedCells;
    }
}

StreamingCellCounts StreamingCellTable::Counts() const noexcept {
    StreamingCellCounts counts;
    for (const uint32 cell : tracked_) {
        const StreamingCellState state = cells_[cell].state;
        counts.loading += state == StreamingCellState::Loading ? 1u : 0u;
        counts.loaded += state == StreamingCellState::Loaded ? 1u : 0u;
        counts.activated += state == StreamingCellState::Activated ? 1u : 0u;
        counts.failed += state == StreamingCellState::Failed ? 1u : 0u;
        counts.held += cells_[cell].held ? 1u : 0u;
    }

    return counts;
}

void StreamingCellTable::ReportCounts() noexcept {
    const StreamingCellCounts counts = Counts();
    TraceStreamingCellCounts(reported_, counts);
    reported_ = counts;
}

uint64 StreamingCellTable::TakeAdoptNanoseconds() noexcept {
    const uint64 spent = adoptNanoseconds_;
    adoptNanoseconds_ = 0;
    return spent;
}

StreamingCellState StreamingCellTable::State(uint32 cell) const noexcept {
    return cell < cells_.Size() ? cells_[cell].state : StreamingCellState::Unloaded;
}

ErrorCode StreamingCellTable::Error(uint32 cell) const noexcept {
    return cell < cells_.Size() ? cells_[cell].error : ErrorCode::None;
}

ObjectHandle StreamingCellTable::Level(uint32 cell) const noexcept {
    return cell < cells_.Size() ? cells_[cell].level : ObjectHandle{};
}

bool StreamingCellTable::IsHeld(uint32 cell) const noexcept {
    return cell < cells_.Size() && cells_[cell].held;
}

} // namespace rocks::detail
