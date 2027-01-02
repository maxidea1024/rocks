#include "TryoutCellSource.h"

#include <LevelAssets/StreamingCellRecord.h>

namespace rocks::editor {

TryoutCellSource::TryoutCellSource(Allocator& allocator, World& world, const TryoutLevelBody& body,
                                   TryoutLevelCells&& cells) noexcept
    : allocator_(allocator), world_(world), body_(body), cells_(Move(cells)), pending_(allocator) {
}

TryoutCellSource::~TryoutCellSource() {
    // 달지 못했으면 NotFound이고 아무 일도 없다.
    (void)world_.RemoveRegenerationPrepareListener(&OnRegenerationPrepare, this);
}

Result<UniquePtr<StreamingCellSource>> TryoutCellSource::Create(Allocator& allocator, World& world,
                                                                const TryoutLevelBody& body,
                                                                TryoutLevelCells&& cells) noexcept {
    using Out = Result<UniquePtr<StreamingCellSource>>;
    auto made =
        UniquePtr<TryoutCellSource>::TryMake(allocator, allocator, world, body, Move(cells));
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto added =
            world.AddRegenerationPrepareListener(&OnRegenerationPrepare, made.Value().Get());
        !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(UniquePtr<StreamingCellSource>(Move(made.Value())));
}

bool TryoutCellSource::OnRegenerationPrepare(void* owner, World& world) noexcept {
    (void)world;
    // 준비한 셀은 스트리밍 쪽이 놓는다.
    static_cast<TryoutCellSource*>(owner)->stale_ = true;
    return false;
}

Result<Array<StreamingCellInfo>> TryoutCellSource::MakeCells(Allocator& allocator) noexcept {
    using Out = Result<Array<StreamingCellInfo>>;
    Array<StreamingCellInfo> cells(allocator);
    if (auto reserved = cells.TryReserve(cells_.records.Size()); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (const StreamingCellRecord& record : cells_.records) {
        auto cell = MakeStreamingCellInfo(allocator, record);
        if (!cell) {
            return Out::Failure(cell.Error());
        }

        (void)cells.TryPushBack(Move(cell.Value()));
    }

    return Out::Success(Move(cells));
}

Result<Array<WorldLayerType>> TryoutCellSource::MakeLayerTypes(Allocator& allocator) noexcept {
    using Out = Result<Array<WorldLayerType>>;
    Array<WorldLayerType> types(allocator);
    auto copied = types.TryAppend(cells_.layerTypes.View());
    return copied ? Out::Success(Move(types)) : Out::Failure(copied.Error());
}

Result<Array<StreamingGrid>> TryoutCellSource::MakeHlodGrids(Allocator& allocator) noexcept {
    using Out = Result<Array<StreamingGrid>>;
    Array<StreamingGrid> grids(allocator);
    auto copied = grids.TryAppend(cells_.hlodGrids.View());
    return copied ? Out::Success(Move(grids)) : Out::Failure(copied.Error());
}

Optional<Color> TryoutCellSource::DebugLayerColor(uint16 layer) const noexcept {
    return layer < body_.streaming.layers.Size()
               ? Optional<Color>(body_.streaming.layers[layer].debugColor)
               : Optional<Color>();
}

usize TryoutCellSource::Find(uint32 cell) const noexcept {
    usize index = 0;
    while (index < pending_.Size() && pending_[index].cell != cell) {
        ++index;
    }

    return index;
}

usize TryoutCellSource::Next(uint64 frame) const noexcept {
    usize best = pending_.Size();
    for (usize index = 0; index < pending_.Size(); ++index) {
        const Pending& pending = pending_[index];
        if (!pending.result && pending.frame != frame &&
            (best == pending_.Size() || pending.priority > pending_[best].priority)) {
            best = index;
        }
    }

    return best;
}

Result<void> TryoutCellSource::StartPrepare(uint32 cell, LoadPriority priority) noexcept {
    if (cell >= cells_.records.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(cell) != pending_.Size()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Pending pending;
    pending.cell = cell;
    pending.priority = priority;
    pending.frame = world_.Clock().FrameIndex();
    return pending_.TryPushBack(Move(pending));
}

void TryoutCellSource::SetPreparePriority(uint32 cell, LoadPriority priority) noexcept {
    if (const usize index = Find(cell); index != pending_.Size()) {
        pending_[index].priority = priority;
    }
}

void TryoutCellSource::CancelPrepare(uint32 cell) noexcept {
    if (const usize index = Find(cell); index != pending_.Size()) {
        (void)pending_.TryRemoveAt(index);
    }
}

bool TryoutCellSource::TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept {
    const usize index = Find(cell);
    if (index == pending_.Size()) {
        return false;
    }

    if (!pending_[index].result) {
        const uint64 frame = world_.Clock().FrameIndex();
        if (preparedFrame_ == frame || Next(frame) != index) {
            return false;
        }

        preparedFrame_ = frame;
        pending_[index].result.Emplace(Prepare(cell));
    }

    out = Move(pending_[index].result.Value());
    (void)pending_.TryRemoveAt(index);
    return true;
}

Result<void> TryoutCellSource::FinishPrepare(uint32 cell) noexcept {
    const usize index = Find(cell);
    if (index == pending_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!pending_[index].result) {
        pending_[index].result.Emplace(Prepare(cell));
    }

    return Result<void>::Success();
}

Result<PreparedLevel> TryoutCellSource::Prepare(uint32 cell) noexcept {
    if (stale_) {
        stale_ = false;
        auto refreshed = RefreshTryoutCells(allocator_, world_, body_, cells_);
        refreshError_ = refreshed ? ErrorCode::None : refreshed.Error();
    }

    if (refreshError_ != ErrorCode::None) {
        return Result<PreparedLevel>::Failure(refreshError_);
    }

    return PrepareTryoutCell(allocator_, world_, body_, cells_, cell, nullptr);
}

} // namespace rocks::editor
