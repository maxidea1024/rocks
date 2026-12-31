#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderData/RuntimeVirtualTextureValues.h>
#include <Renderer/VirtualTextureCells.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

// 테이블 한 변의 1/4이 칸 하나의 상한이다. 그래서 칸 하나는 테이블의 1/16을 넘지 않는다.
constexpr uint32 CellHeadroomLog2 = 2;

// 자리마다 하나뿐인 키다.
uint32 BlockKey(uint32 x, uint32 y, uint32 sizeLog2) noexcept {
    return VirtualTextureTablePlace{sizeLog2, x >> sizeLog2, y >> sizeLog2}.Key();
}

uint32 BlockKey(const VirtualTextureTableBlock& block) noexcept {
    return BlockKey(block.x, block.y, block.sizeLog2);
}

} // namespace

uint64 VirtualTextureTableExtent::ByteCount() const noexcept {
    uint64 texels = 0;
    for (uint32 mip = 0; mip < mips; ++mip) {
        texels += uint64{math::Max(width >> mip, 1u)} * math::Max(height >> mip, 1u);
    }

    return texels * sizeof(uint32);
}

VirtualTextureTableExtent MakeVirtualTextureTableExtent(uint32 columns, uint32 rows,
                                                        uint32 maxLevel, bool isAdaptive) noexcept {
    if (!isAdaptive || !UsesVirtualTextureCells(columns, rows)) {
        return {columns, rows, maxLevel + 1};
    }

    const VirtualTextureTableLayout layout = MakeVirtualTextureTableLayout(columns, rows);
    const uint32 side = 1u << layout.sideLog2;
    return {side, side, layout.MaxMip(maxLevel) + 1};
}

uint32 VirtualTextureTableLayout::MaxMip(uint32 maxLevel) const noexcept {
    return math::Max(cellLevels, maxLevel - math::Min(maxLevel, cellLevels));
}

bool UsesVirtualTextureCells(uint32 columns, uint32 rows) noexcept {
    return AdaptiveVirtualTextureCellLevels(
               IntVec2(static_cast<int32>(columns), static_cast<int32>(rows))) != 0;
}

VirtualTextureTableLayout MakeVirtualTextureTableLayout(uint32 columns, uint32 rows) noexcept {
    ROCKS_ASSERT(UsesVirtualTextureCells(columns, rows));
    const uint32 pages = FloorLog2(math::Max(columns, rows));
    VirtualTextureTableLayout layout;
    layout.cellLevels = AdaptiveVirtualTextureCellLevels(
        IntVec2(static_cast<int32>(columns), static_cast<int32>(rows)));
    layout.sideLog2 = layout.cellLevels + CellHeadroomLog2;
    layout.gridLog2 = pages - layout.cellLevels;
    layout.cellColumns = math::Max(columns >> layout.cellLevels, 1u);
    layout.cellRows = math::Max(rows >> layout.cellLevels, 1u);
    return layout;
}

VirtualTextureCells::VirtualTextureCells(Allocator& allocator) noexcept
    : table_(allocator), cells_(allocator), cellOfBlock_(allocator), wanted_(allocator),
      refused_(allocator), changed_(allocator), sorted_(allocator), idle_(allocator) {
}

Result<void> VirtualTextureCells::Reset(uint32 columns, uint32 rows, uint32 maxCells) noexcept {
    layout_ = MakeVirtualTextureTableLayout(columns, rows);
    maxCells_ = maxCells;
    isActive_ = false;
    cells_.Clear();
    cellOfBlock_.Clear();
    wanted_.Clear();
    refused_.Clear();
    changed_.Clear();
    needsRebuild_ = true;
    ++revision_;
    if (auto reset = table_.Reset(layout_.sideLog2); !reset) {
        return reset;
    }

    // 거친 쪽과 간접 값이다. 빈 테이블의 첫 두 자리라 늘 (0, 0)과 그 오른쪽이다.
    auto coarse = table_.Allocate(layout_.gridLog2);
    if (!coarse) {
        return Result<void>::Failure(coarse.Error());
    }

    auto indirection = table_.Allocate(layout_.gridLog2);
    if (!indirection) {
        return Result<void>::Failure(indirection.Error());
    }

    ROCKS_ASSERT(coarse.Value().x == 0 && coarse.Value().y == 0);
    ROCKS_ASSERT(indirection.Value().x == 1u << layout_.gridLog2 && indirection.Value().y == 0);
    isActive_ = true;
    return Result<void>::Success();
}

void VirtualTextureCells::Clear(uint32 maxCells) noexcept {
    maxCells_ = maxCells;
    for (const auto entry : cells_) {
        table_.Free(entry.value.block);
    }

    cells_.Clear();
    cellOfBlock_.Clear();
    wanted_.Clear();
    refused_.Clear();
    changed_.Clear();
    needsRebuild_ = true;
    ++revision_;
}

bool VirtualTextureCells::BeginFrame(uint64 frame) noexcept {
    counters_ = Counters{};
    if (!HasChanges() || cells_.IsEmpty()) {
        return false;
    }

    for (auto entry : cells_) {
        if (needsRebuild_ || IsChanged(entry.key)) {
            entry.value.placedFrame = frame;
        }
    }

    lastChangeFrame_ = frame;
    return true;
}

void VirtualTextureCells::Fail() noexcept {
    for (auto entry : cells_) {
        if (needsRebuild_ || IsChanged(entry.key)) {
            entry.value.placedFrame = NumericLimits<uint64>::Max();
        }
    }
}

void VirtualTextureCells::Touch(uint32 cell, uint32 size, uint64 frame) noexcept {
    if (Cell* const entry = cells_.Find(cell); entry != nullptr) {
        uint64& used = entry->usedFrames[math::Min(size, entry->block.sizeLog2)];
        used = math::Max(used, frame);
    }
}

uint32 VirtualTextureCells::CellOf(const VirtualTexturePage& page) const noexcept {
    const uint32 shift = layout_.cellLevels - page.level;
    return (page.y >> shift) * layout_.cellColumns + (page.x >> shift);
}

VirtualTexturePage VirtualTextureCells::RootOf(uint32 cell) const noexcept {
    return VirtualTexturePage{layout_.cellLevels, cell % layout_.cellColumns,
                              cell / layout_.cellColumns};
}

VirtualTextureCells::Cell* VirtualTextureCells::FindAt(uint32 x, uint32 y, uint32& cell) noexcept {
    for (uint32 size = 1; size <= layout_.cellLevels; ++size) {
        if (const uint32* found = cellOfBlock_.Find(BlockKey(x, y, size)); found != nullptr) {
            cell = *found;
            return cells_.Find(cell);
        }
    }

    return nullptr;
}

Result<void> VirtualTextureCells::AddWanted(uint32 cell, uint32 size, uint64 count) noexcept {
    auto wanted = wanted_.FindOrAdd(cell, Wanted{});
    if (!wanted) {
        return Result<void>::Failure(wanted.Error());
    }

    Wanted& value = *wanted.Value().value;
    value.size = math::Max(value.size, math::Min(size, layout_.cellLevels));
    value.count += count;
    return Result<void>::Success();
}

Result<VirtualTextureCellRequest>
VirtualTextureCells::AddRequest(const VirtualTextureRequest& request, uint64 count,
                                uint64 boardFrame, uint64 cleanSince) noexcept {
    using Out = Result<VirtualTextureCellRequest>;
    VirtualTextureCellRequest result;
    const uint32 mip = request.page.level;
    const uint32 side = 1u << layout_.gridLog2;
    uint32 cell = 0;
    uint32 wantedSize = 0;
    if (mip <= layout_.gridLog2 && request.page.x < side >> mip && request.page.y < side >> mip) {
        // 거친 쪽이다. 자리는 바뀌지 않는다.
        result.page = {layout_.cellLevels + mip, request.page.x, request.page.y};
        result.isValid = true;
        if (request.finer == 0 || request.page.x >= layout_.cellColumns ||
            request.page.y >= layout_.cellRows) {
            return Out::Success(result);
        }

        cell = CellOf(result.page);
        // 자리가 생긴 뒤에 온 옛 판이다. 칸을 읽은 판이 제 크기를 알려 준다.
        if (cells_.Contains(cell)) {
            result.isWaiting = true;
            return Out::Success(result);
        }

        wantedSize = request.finer;
    } else {
        Cell* const entry = FindAt(request.page.x << mip, request.page.y << mip, cell);
        if (entry == nullptr || boardFrame < entry->placedFrame || mip > entry->block.sizeLog2) {
            result.isWaiting = true;
            return Out::Success(result);
        }

        const uint32 depth = entry->block.sizeLog2 - mip;
        const VirtualTexturePage root = RootOf(cell);
        result.page = {layout_.cellLevels - depth,
                       (root.x << depth) + request.page.x - (entry->block.x >> mip),
                       (root.y << depth) + request.page.y - (entry->block.y >> mip)};
        result.isValid = true;
        entry->usedFrames[depth] = math::Max(entry->usedFrames[depth], boardFrame);
        if (request.finer == 0 || depth == layout_.cellLevels) {
            return Out::Success(result);
        }

        wantedSize = depth + request.finer;
    }

    // 배치가 마지막으로 바뀐 뒤에 거절되었고, 쓰지 않는 깊이가 나올 만큼 기다렸으면 더 나아지지
    // 않는다.
    const uint64* const refused = refused_.Find(cell);
    result.isWaiting = refused == nullptr || *refused <= lastChangeFrame_ ||
                       boardFrame <= math::Max(lastChangeFrame_, cleanSince) + threshold_;
    if (auto added = AddWanted(cell, wantedSize, count); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(result);
}

Result<uint32> VirtualTextureCells::ApplyRequests(uint32 budget, uint32 threshold,
                                                  uint64 frame) noexcept {
    using Out = Result<uint32>;
    threshold_ = threshold;
    sorted_.Clear();
    for (const auto entry : wanted_) {
        const uint64* const refused = refused_.Find(entry.key);
        const WantedCell wanted{entry.key, entry.value, refused != nullptr ? *refused : 0};
        if (auto pushed = sorted_.TryPushBack(wanted); !pushed) {
            wanted_.Clear();
            return Out::Failure(pushed.Error());
        }
    }

    wanted_.Clear();
    // 거절된 칸은 나중에, 거절된 지 오래된 것부터 다시 해 본다. 그래야 몇 칸이 예산을 다 쓰지
    // 않는다.
    sorted_.Sort([](const WantedCell& left, const WantedCell& right) noexcept {
        if (left.refusedFrame != right.refusedFrame) {
            return left.refusedFrame < right.refusedFrame;
        }

        return left.wanted.count != right.wanted.count ? left.wanted.count > right.wanted.count
                                                       : left.cell < right.cell;
    });
    uint32 tried = 0;
    uint32 grown = 0;
    for (const WantedCell& entry : sorted_) {
        if (tried >= budget) {
            break;
        }

        const auto changed = Grow(entry.cell, entry.wanted.size, threshold, frame);
        if (!changed) {
            return Out::Failure(changed.Error());
        }

        tried += changed.Value() != VirtualTextureCellChange::None ? 1 : 0;
        grown += changed.Value() == VirtualTextureCellChange::Grown ? 1 : 0;
    }

    return Out::Success(grown);
}

Result<VirtualTextureCellChange>
VirtualTextureCells::Grow(uint32 cell, uint32 size, uint32 threshold, uint64 frame) noexcept {
    using Out = Result<VirtualTextureCellChange>;
    size = math::Min(size, layout_.cellLevels);
    const Cell* const existing = cells_.Find(cell);
    const uint32 current = existing != nullptr ? existing->block.sizeLog2 : 0;
    if (size <= current) {
        return Out::Success(VirtualTextureCellChange::None);
    }

    auto placed = TryPlace(cell, size, frame);
    if (placed && !placed.Value()) {
        placed = PlaceByShrinking(cell, size, threshold, frame);
    }

    while (placed && !placed.Value() && size > current + 1) {
        --size;
        placed = TryPlace(cell, size, frame);
    }

    if (!placed) {
        return Out::Failure(placed.Error());
    }

    if (placed.Value()) {
        return Out::Success(VirtualTextureCellChange::Grown);
    }

    ++counters_.refused;
    auto added = refused_.InsertOrAssign(cell, frame);
    return added ? Out::Success(VirtualTextureCellChange::Refused) : Out::Failure(added.Error());
}

Result<bool> VirtualTextureCells::TryPlace(uint32 cell, uint32 size, uint64 frame) noexcept {
    using Out = Result<bool>;
    Cell* entry = cells_.Find(cell);
    if (entry == nullptr && cells_.Count() >= maxCells_) {
        return Out::Success(false);
    }

    VirtualTextureTableBlock block;
    if (const auto allocated = table_.Allocate(size)) {
        block = allocated.Value();
        if (auto inserted = cellOfBlock_.Insert(BlockKey(block), cell); !inserted) {
            table_.Free(block);
            return Out::Failure(inserted.Error());
        }

        auto added = cells_.FindOrAdd(cell, Cell{});
        if (!added) {
            (void)cellOfBlock_.Erase(BlockKey(block));
            table_.Free(block);
            return Out::Failure(added.Error());
        }

        entry = added.Value().value;
        if (entry->block.sizeLog2 > 0) {
            (void)cellOfBlock_.Erase(BlockKey(entry->block));
            table_.Free(entry->block);
        }
    } else if (allocated.Error() != ErrorCode::CapacityExceeded) {
        return Out::Failure(allocated.Error());
    } else if (entry != nullptr && table_.CanExpand(entry->block, size, block)) {
        // 제 자리의 둘레가 비었다. 제 자리를 먼저 내놓아야 들어간다.
        if (auto inserted = cellOfBlock_.Insert(BlockKey(block), cell); !inserted) {
            return Out::Failure(inserted.Error());
        }

        (void)cellOfBlock_.Erase(BlockKey(entry->block));
        table_.Free(entry->block);
        const auto expanded = table_.Allocate(size);
        ROCKS_ASSERT(expanded.IsOk() && expanded.Value() == block);
        (void)expanded;
    } else {
        return Out::Success(false);
    }

    entry->block = block;
    entry->placedFrame = frame;
    entry->usedFrames[size] = frame;
    (void)refused_.Erase(cell);
    MarkChanged(cell, frame);
    ++counters_.grown;
    return Out::Success(true);
}

Result<bool> VirtualTextureCells::PlaceByShrinking(uint32 cell, uint32 size, uint32 threshold,
                                                   uint64 frame) noexcept {
    using Out = Result<bool>;
    if (auto collected = CollectIdle(cell, threshold, frame); !collected) {
        return Out::Failure(collected.Error());
    }

    usize removed = idle_.Size();
    auto placed = Out::Success(false);
    if (cells_.Find(cell) == nullptr && cells_.Count() >= maxCells_) {
        // 칸의 수가 모자라면 작아지는 것으로는 자리가 나지 않는다. 하나를 먼저 없앤다.
        for (removed = 0; removed < idle_.Size() && idle_[removed].size > 0;) {
            ++removed;
        }

        if (removed == idle_.Size()) {
            return placed;
        }

        Shrink(idle_[removed], frame);
        placed = TryPlace(cell, size, frame);
    }

    for (usize index = 0; index < idle_.Size() && placed && !placed.Value(); ++index) {
        if (index != removed) {
            Shrink(idle_[index], frame);
            placed = TryPlace(cell, size, frame);
        }
    }

    return placed;
}

Result<void> VirtualTextureCells::CollectIdle(uint32 grown, uint32 threshold,
                                              uint64 frame) noexcept {
    idle_.Clear();
    if (busyFrame_ == frame && busyRevision_ == revision_) {
        return Result<void>::Success();
    }

    bool isBusy = true;
    for (const auto entry : cells_) {
        const Cell& cell = entry.value;
        const uint32 size = cell.block.sizeLog2;
        uint32 needed = size;
        while (needed > 0 &&
               (cell.usedFrames[needed] == 0 || frame > cell.usedFrames[needed] + threshold)) {
            --needed;
        }

        isBusy = isBusy && needed == size;
        if (entry.key == grown || needed == size) {
            continue;
        }

        if (auto pushed = idle_.TryPushBack(IdleCell{entry.key, needed, cell.usedFrames[size]});
            !pushed) {
            return pushed;
        }
    }

    if (isBusy) {
        busyFrame_ = frame;
        busyRevision_ = revision_;
    }

    idle_.Sort([](const IdleCell& left, const IdleCell& right) noexcept {
        return left.usedFrame != right.usedFrame ? left.usedFrame < right.usedFrame
                                                 : left.cell < right.cell;
    });
    return Result<void>::Success();
}

void VirtualTextureCells::Shrink(const IdleCell& idle, uint64 frame) noexcept {
    Cell& cell = *cells_.Find(idle.cell);
    (void)cellOfBlock_.Erase(BlockKey(cell.block));
    table_.Free(cell.block);
    ++counters_.shrunk;
    MarkChanged(idle.cell, frame);
    if (idle.size > 0) {
        // 방금 비운 자리가 있으므로 할당 실패가 아니면 된다.
        auto block = table_.Allocate(idle.size);
        if (block) {
            if (cellOfBlock_.Insert(BlockKey(block.Value()), idle.cell)) {
                cell.block = block.Value();
                cell.placedFrame = frame;
                return;
            }

            table_.Free(block.Value());
        }
    }

    // 자리를 적을 메모리도 없으면 없앤다. 거친 쪽을 읽고, 다시 필요하면 다시 만든다.
    (void)cells_.Erase(idle.cell);
    (void)refused_.Erase(idle.cell);
}

void VirtualTextureCells::MarkChanged(uint32 cell, uint64 frame) noexcept {
    ++revision_;
    lastChangeFrame_ = frame;
    if (!changed_.Add(cell)) {
        needsRebuild_ = true;
    }
}

void VirtualTextureCells::ClearChanges() noexcept {
    if (builtRevision_ == revision_) {
        changed_.Clear();
        needsRebuild_ = false;
    }
}

bool VirtualTextureCells::FindPlace(const VirtualTexturePage& page,
                                    VirtualTextureTablePlace& place) const noexcept {
    if (page.level >= layout_.cellLevels) {
        place = {page.level - layout_.cellLevels, page.x, page.y};
        return true;
    }

    const Cell* const cell = cells_.Find(CellOf(page));
    const uint32 depth = layout_.cellLevels - page.level;
    if (cell == nullptr || depth > cell->block.sizeLog2) {
        return false;
    }

    const uint32 mip = cell->block.sizeLog2 - depth;
    const uint32 mask = (1u << depth) - 1;
    place = {mip, (cell->block.x >> mip) + (page.x & mask),
             (cell->block.y >> mip) + (page.y & mask)};
    return true;
}

VirtualTextureTablePlace VirtualTextureCells::RootPlaceOf(uint32 cell) const noexcept {
    const VirtualTextureTableBlock& block = cells_.Find(cell)->block;
    return {block.sizeLog2, block.x >> block.sizeLog2, block.y >> block.sizeLog2};
}

VirtualTextureTablePlace VirtualTextureCells::IndirectionPlaceOf(uint32 cell) const noexcept {
    return {0, (1u << layout_.gridLog2) + cell % layout_.cellColumns, cell / layout_.cellColumns};
}

uint32 VirtualTextureCells::IndirectionOf(uint32 cell) const noexcept {
    const Cell* const entry = cells_.Find(cell);
    return entry != nullptr
               ? EncodeVirtualTextureCell(entry->block.x, entry->block.y, entry->block.sizeLog2)
               : 0;
}

} // namespace rocks::render
