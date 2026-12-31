#include <Renderer/VirtualTextureCells.h>
#include <Renderer/VirtualTexturePageMap.h>
#include <Shared/VirtualTextureLayout.h>

namespace rocks::render {

// 셰이더와 같은 값이다.
static_assert(VirtualTextureRequestCoordinateBits ==
              virtual_texture_layout::VirtualTextureRequestCoordinateBits);
static_assert(VirtualTextureRequestCoordinateMask ==
              virtual_texture_layout::VirtualTextureRequestCoordinateMask);
static_assert(VirtualTextureRequestLevelShift ==
              virtual_texture_layout::VirtualTextureRequestLevelShift);
static_assert(VirtualTextureRequestLevelMask ==
              virtual_texture_layout::VirtualTextureRequestLevelMask);
static_assert(VirtualTextureRequestSpaceShift ==
              virtual_texture_layout::VirtualTextureRequestSpaceShift);
static_assert(VirtualTextureRequestLevelBias ==
              virtual_texture_layout::VirtualTextureRequestLevelBias);
static_assert(VirtualTextureRequestNone == virtual_texture_layout::VirtualTextureRequestNone);
static_assert(VirtualTextureEntryTileBits == virtual_texture_layout::VirtualTextureEntryTileBits);
static_assert(VirtualTextureEntryTileMask == virtual_texture_layout::VirtualTextureEntryTileMask);
static_assert(VirtualTextureEntryLevelShift ==
              virtual_texture_layout::VirtualTextureEntryLevelShift);
static_assert(VirtualTextureEntryLevelMask == virtual_texture_layout::VirtualTextureEntryLevelMask);
static_assert(VirtualTextureCellCoordinateBits ==
              virtual_texture_layout::VirtualTextureCellCoordinateBits);
static_assert(VirtualTextureCellCoordinateMask ==
              virtual_texture_layout::VirtualTextureCellCoordinateMask);
static_assert(VirtualTextureCellSizeShift == virtual_texture_layout::VirtualTextureCellSizeShift);
static_assert(VirtualTextureCellSizeMask == virtual_texture_layout::VirtualTextureCellSizeMask);
static_assert(VirtualTextureCellValid == virtual_texture_layout::VirtualTextureCellValid);
static_assert(VirtualTextureFeedbackColumns ==
              virtual_texture_layout::VirtualTextureFeedbackColumns);
static_assert(VirtualTextureFeedbackOpaqueColumn ==
              virtual_texture_layout::VirtualTextureFeedbackOpaqueColumn);

namespace {

uint32 EntryOf(uint32 tile, uint32 poolColumns, uint32 level) noexcept {
    return EncodeVirtualTextureEntry(tile % poolColumns, tile / poolColumns, level);
}

} // namespace

uint32 VirtualTexturePageTableEdits::CountForMip(uint32 mip) const noexcept {
    uint32 count = 0;
    while (count < edits.Size() && edits[count].place.mip >= mip) {
        ++count;
    }

    return count;
}

Result<void> VirtualTexturePageMap::Map(const VirtualTexturePage& page, uint32 tile) noexcept {
    const uint64 key = page.Key();
    if (tiles_.Contains(key)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto inserted = tiles_.Insert(key, tile);
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    ++revision_;
    if (!changed_.Add(key)) {
        rebuild_ = true;
    }

    return Result<void>::Success();
}

void VirtualTexturePageMap::Unmap(const VirtualTexturePage& page) noexcept {
    const uint64 key = page.Key();
    if (!tiles_.Erase(key)) {
        return;
    }

    ++revision_;
    // 적을 자리가 없으면 전체를 다시 만든다. 빠진 페이지를 잊으면 테이블이 남의 타일을 가리킨다.
    if (!changed_.Add(key)) {
        rebuild_ = true;
    }
}

void VirtualTexturePageMap::Clear() noexcept {
    tiles_.Clear();
    changed_.Clear();
    RequestRebuild();
}

uint32 VirtualTexturePageMap::Find(const VirtualTexturePage& page) const noexcept {
    const uint32* tile = tiles_.Find(page.Key());
    return tile != nullptr ? *tile : NoTile;
}

uint32 VirtualTexturePageMap::FindNearest(const VirtualTexturePage& page,
                                          VirtualTexturePage& found) const noexcept {
    for (uint32 level = page.level; level <= maxLevel_; ++level) {
        const VirtualTexturePage ancestor = page.AncestorAt(level);
        const uint32 tile = Find(ancestor);
        if (tile != NoTile) {
            found = ancestor;
            return tile;
        }
    }

    return NoTile;
}

bool VirtualTexturePageMap::HasChangedAncestor(const VirtualTexturePage& page,
                                               uint32 changedLevels) const noexcept {
    for (uint32 level = page.level + 1; level <= maxLevel_; ++level) {
        if ((changedLevels >> level & 1u) != 0 && changed_.Contains(page.AncestorAt(level).Key())) {
            return true;
        }
    }

    return false;
}

uint32 VirtualTexturePageMap::EntryAt(const VirtualTexturePage& page,
                                      uint32 poolColumns) const noexcept {
    VirtualTexturePage source;
    const uint32 tile = FindNearest(page, source);
    return tile != NoTile ? EntryOf(tile, poolColumns, source.level) : 0;
}

Result<void>
VirtualTexturePageMap::BuildCellEdits(uint32 poolColumns, uint32 changedLevels,
                                      const VirtualTextureCells& cells,
                                      VirtualTexturePageTableEdits& out) const noexcept {
    Result<void> status = Result<void>::Success();
    const auto push = [&](const VirtualTextureTablePlace& place, uint32 entry) noexcept {
        if (status) {
            status = out.edits.TryPushBack(VirtualTexturePageTableEdit{place, entry});
        }
    };
    cells.ForEach([&](uint32 cell, const VirtualTextureCells::Cell&) noexcept {
        const VirtualTexturePage root = cells.RootOf(cell);
        if (out.clear || cells.IsChanged(cell) || changed_.Contains(root.Key()) ||
            HasChangedAncestor(root, changedLevels)) {
            push(cells.RootPlaceOf(cell), EntryAt(root, poolColumns));
        }

        if (out.clear) {
            push(cells.IndirectionPlaceOf(cell), cells.IndirectionOf(cell));
        }
    });
    if (!out.clear) {
        cells.ForEachChanged([&](uint32 cell) noexcept {
            push(cells.IndirectionPlaceOf(cell), cells.IndirectionOf(cell));
        });
    }

    return status;
}

Result<void> VirtualTexturePageMap::BuildEdits(uint32 poolColumns,
                                               VirtualTexturePageTableEdits& out,
                                               VirtualTextureCells* cells) noexcept {
    out.edits.Clear();
    out.clear = rebuild_ || (cells != nullptr && cells->NeedsRebuild());
    // 테이블에 자리가 없는 페이지는 적지 않는다. 그 칸이 커지면 칸을 다시 채울 때 적는다.
    const auto push = [&out, cells](const VirtualTexturePage& page, uint32 entry) noexcept {
        VirtualTextureTablePlace place{page.level, page.x, page.y};
        return cells != nullptr && !cells->FindPlace(page, place)
                   ? Result<void>::Success()
                   : out.edits.TryPushBack(VirtualTexturePageTableEdit{place, entry});
    };
    uint32 changedLevels = 0;
    if (!out.clear) {
        for (const uint64 key : changed_) {
            const VirtualTexturePage page = VirtualTexturePage::FromKey(key);
            changedLevels |= 1u << page.level;
            if (auto pushed = push(page, EntryAt(page, poolColumns)); !pushed) {
                return pushed;
            }
        }
    }

    if (cells != nullptr) {
        if (auto built = BuildCellEdits(poolColumns, changedLevels, *cells, out); !built) {
            return built;
        }
    }

    if (out.clear || changedLevels != 0 || (cells != nullptr && cells->HasChanges())) {
        for (const auto entry : tiles_) {
            const VirtualTexturePage page = VirtualTexturePage::FromKey(entry.key);
            const bool refilled = cells != nullptr && page.level < cells->Layout().cellLevels &&
                                  cells->IsChanged(cells->CellOf(page));
            if (!out.clear && (changed_.Contains(entry.key) ||
                               (!refilled && !HasChangedAncestor(page, changedLevels)))) {
                continue;
            }

            if (auto pushed = push(page, EntryOf(entry.value, poolColumns, page.level)); !pushed) {
                return pushed;
            }
        }
    }

    // mip이 키의 위쪽 bit이므로 거친 것부터 놓인다.
    out.edits.Sort([](const VirtualTexturePageTableEdit& left,
                      const VirtualTexturePageTableEdit& right) noexcept {
        return left.place.Key() > right.place.Key();
    });
    builtRevision_ = revision_;
    if (cells != nullptr) {
        cells->MarkBuilt();
    }

    return Result<void>::Success();
}

void VirtualTexturePageMap::ClearChanges() noexcept {
    if (builtRevision_ != revision_) {
        return;
    }

    changed_.Clear();
    rebuild_ = false;
}

} // namespace rocks::render
