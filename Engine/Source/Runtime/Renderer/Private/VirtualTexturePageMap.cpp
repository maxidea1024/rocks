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
    while (count < edits.Size() && edits[count].page.level >= mip) {
        ++count;
    }

    return count;
}

Result<void> VirtualTexturePageMap::Map(const VirtualTexturePage& page, uint32 tile) noexcept {
    const uint32 key = page.Key();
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
    const uint32 key = page.Key();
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

Result<void> VirtualTexturePageMap::BuildEdits(uint32 poolColumns,
                                               VirtualTexturePageTableEdits& out) noexcept {
    out.edits.Clear();
    out.clear = rebuild_;
    uint32 changedLevels = 0;
    if (!rebuild_) {
        for (const uint32 key : changed_) {
            const VirtualTexturePage page = VirtualTexturePage::FromKey(key);
            changedLevels |= 1u << page.level;
            VirtualTexturePage source;
            const uint32 tile = FindNearest(page, source);
            const uint32 entry = tile != NoTile ? EntryOf(tile, poolColumns, source.level) : 0;
            if (auto pushed = out.edits.TryPushBack(VirtualTexturePageTableEdit{page, entry});
                !pushed) {
                return pushed;
            }
        }
    }

    if (rebuild_ || changedLevels != 0) {
        for (const auto entry : tiles_) {
            const VirtualTexturePage page = VirtualTexturePage::FromKey(entry.key);
            if (!rebuild_ &&
                (changed_.Contains(entry.key) || !HasChangedAncestor(page, changedLevels))) {
                continue;
            }

            if (auto pushed = out.edits.TryPushBack(VirtualTexturePageTableEdit{
                    page, EntryOf(entry.value, poolColumns, page.level)});
                !pushed) {
                return pushed;
            }
        }
    }

    // level이 키의 위쪽 bit이므로 거친 것부터 놓인다.
    out.edits.Sort([](const VirtualTexturePageTableEdit& left,
                      const VirtualTexturePageTableEdit& right) noexcept {
        return left.page.Key() > right.page.Key();
    });
    builtRevision_ = revision_;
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
