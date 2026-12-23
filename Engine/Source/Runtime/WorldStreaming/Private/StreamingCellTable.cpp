#include "StreamingCellTable.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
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
        }
    }

    return dropped;
}

void StreamingCellTable::RemoveLevel(World& world, uint32 cell) noexcept {
    // 알림이 이 셀을 밖에서 내린 것으로 보지 않게 먼저 적는다.
    const ObjectHandle level = cells_[cell].level;
    cells_[cell].level = {};
    cells_[cell].leaving = level;
    cells_[cell].state = StreamingCellState::Unloaded;
    ++stats_.deactivatedCells;
    if (auto destroyed = world.DestroyLevel(level); !destroyed) {
        Log::Error(LogStreamingCells, "Streaming cell {Cell} could not be removed: {Error}",
                   infos_[cell].name.View(), ErrorCodeName(destroyed.Error()));
    }
}

void StreamingCellTable::Release(World& world, const StreamingCellSelection& wanted) noexcept {
    for (usize index = 0; index < tracked_.Size();) {
        const uint32 cell = tracked_[index];
        const StreamingCellDemand& demand = wanted.Demands()[cell];
        const StreamingCellState state = cells_[cell].state;
        if (demand.target == StreamingCellTarget::Unloaded) {
            if (state == StreamingCellState::Loading || state == StreamingCellState::Loaded) {
                DropPrepared(cell);
            } else if (state == StreamingCellState::Activated) {
                RemoveLevel(world, cell);
            } else {
                cells_[cell].state = StreamingCellState::Unloaded;
                cells_[cell].error = ErrorCode::None;
            }
        } else if (demand.target == StreamingCellTarget::Loaded &&
                   state == StreamingCellState::Activated) {
            // 편입한 Actor는 되돌릴 수 없어 새로 준비한다. 옛 Level이 에셋을 쥔 동안 먼저 걸어야
            // 에셋을 다시 읽지 않는다.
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
        if (cells_[cell].state != StreamingCellState::Loading) {
            continue;
        }

        auto result = Result<PreparedLevel>::Failure(ErrorCode::NotReady);
        if (!source_->TakePrepared(cell, result)) {
            continue;
        }

        --loading_;
        if (result && result.Value().StreamingCell() != static_cast<int32>(cell)) {
            result = Result<PreparedLevel>::Failure(ErrorCode::InvalidArgument);
        }

        if (!result) {
            Fail(cell, result.Error(), "loaded");
            continue;
        }

        if (auto kept = prepared_.TryEmplaceBack(cell, Move(result.Value())); !kept) {
            Fail(cell, kept.Error(), "loaded");
            continue;
        }

        cells_[cell].state = StreamingCellState::Loaded;
    }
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

    PreparedLevel prepared = Move(prepared_[index].level);
    (void)prepared_.TryRemoveAt(index);
    adopting_ = cell;
    auto adopted = AdoptPreparedLevel(world, Move(prepared));
    adopting_ = NoCell;
    if (!adopted) {
        if (!cells_[cell].level.IsNull()) {
            RemoveLevel(world, cell);
        }

        Fail(cell, adopted.Error(), "added to the world");
        return;
    }

    ++stats_.activatedCells;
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
        cell.state = StreamingCellState::Unloaded;
        ++stats_.deactivatedCells;
    }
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

} // namespace rocks::detail
