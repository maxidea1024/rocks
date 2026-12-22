#include "CookedCellSource.h"

#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellRecord.h>

namespace rocks {

CookedCellSource::CookedCellSource(Allocator& allocator, LevelLoader& loader) noexcept
    : allocator_(allocator), loader_(loader), map_(allocator), pending_(allocator) {
}

CookedCellSource::~CookedCellSource() {
    // 티켓이 먼저 사라져야 결과 callback이 사라진 자리를 쓰지 않는다.
    for (UniquePtr<Pending>& pending : pending_) {
        pending->ticket.Release();
    }

    loader_.SetPrepareBudget({});
}

Result<UniquePtr<StreamingCellSource>>
CookedCellSource::Create(Allocator& allocator, LevelLoader& loader, AssetId map) noexcept {
    using Out = Result<UniquePtr<StreamingCellSource>>;
    if (loader.Manager() == nullptr) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    auto lease = loader.Manager()->AcquireResidentLease(map);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    auto made = UniquePtr<CookedCellSource>::TryMake(allocator, allocator, loader);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto named = made.Value()->map_.TryAssign(map, ""); !named) {
        return Out::Failure(named.Error());
    }

    made.Value()->lease_ = Move(lease.Value());
    return Out::Success(UniquePtr<StreamingCellSource>(Move(made.Value())));
}

Result<Array<StreamingCellInfo>> CookedCellSource::MakeCells(Allocator& allocator) noexcept {
    using Out = Result<Array<StreamingCellInfo>>;
    AssetManager& manager = *loader_.Manager();
    Array<StreamingCellInfo> cells(allocator);
    auto read = Result<void>::Success();
    auto opened = manager.With(lease_, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto asset = registry.Resolve<LevelAsset>(registry.OwnerAccess(), object);
        if (!asset) {
            read = Result<void>::Failure(asset.Error());
            return;
        }

        auto level = asset.Value().Get();
        if (!level) {
            read = Result<void>::Failure(level.Error());
            return;
        }

        const Array<StreamingCellRecord>& records = level.Value()->streamingCells;
        read = cells.TryReserve(records.Size());
        for (usize index = 0; read && index < records.Size(); ++index) {
            auto cell = MakeStreamingCellInfo(allocator, records[index]);
            read =
                cell ? cells.TryPushBack(Move(cell.Value())) : Result<void>::Failure(cell.Error());
        }
    });
    if (!opened) {
        return Out::Failure(opened.Error());
    }

    return read ? Out::Success(Move(cells)) : Out::Failure(read.Error());
}

usize CookedCellSource::Find(uint32 cell) const noexcept {
    usize index = 0;
    while (index < pending_.Size() && pending_[index]->cell != cell) {
        ++index;
    }

    return index;
}

Result<void> CookedCellSource::StartPrepare(uint32 cell, LoadPriority priority) noexcept {
    if (Find(cell) != pending_.Size()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = UniquePtr<Pending>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Pending& pending = *made.Value();
    pending.cell = cell;
    auto callback = PreparedLevelCallback::TryCreate(
        allocator_, [&pending](Result<PreparedLevel> prepared) noexcept {
            pending.result.Emplace(Move(prepared));
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto reserved = pending_.TryReserve(pending_.Size() + 1); !reserved) {
        return reserved;
    }

    LevelLoadOptions options;
    options.priority = priority;
    options.streamingCell = static_cast<int32>(cell);
    auto ticket = loader_.RequestPreparedLevel(map_, options, Move(callback.Value()));
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    pending.ticket = Move(ticket.Value());
    // 자리를 확보했다.
    (void)pending_.TryPushBack(Move(made.Value()));
    return Result<void>::Success();
}

void CookedCellSource::SetPreparePriority(uint32 cell, LoadPriority priority) noexcept {
    if (const usize index = Find(cell); index != pending_.Size()) {
        // 바꾸지 못해도 앞 우선순위로 준비가 이어진다.
        (void)loader_.SetPriority(pending_[index]->ticket, priority);
    }
}

void CookedCellSource::CancelPrepare(uint32 cell) noexcept {
    if (const usize index = Find(cell); index != pending_.Size()) {
        pending_[index]->ticket.Release();
        (void)pending_.TryRemoveAtSwap(index);
    }
}

bool CookedCellSource::TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept {
    const usize index = Find(cell);
    if (index == pending_.Size() || !pending_[index]->result) {
        return false;
    }

    out = Move(pending_[index]->result.Value());
    (void)pending_.TryRemoveAtSwap(index);
    return true;
}

void CookedCellSource::SetPrepareBudget(uint64 nanoseconds) noexcept {
    LevelPrepareBudget budget;
    budget.nanoseconds = nanoseconds;
    loader_.SetPrepareBudget(budget);
}

uint64 CookedCellSource::LastPrepareNanoseconds() const noexcept {
    return loader_.Stats().lastPrepareNanoseconds;
}

} // namespace rocks
