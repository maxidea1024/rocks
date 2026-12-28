#include <Renderer/VirtualTexturePool.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// UE r.VT.Residency.* 기본값이다(VirtualTexturePhysicalSpace.cpp:20–54).
constexpr float ResidencyBound = 0.95f;
constexpr float ResidencyAdjustmentRate = 0.2f;
constexpr float ResidencyMaxMipBias = 4.0f;

bool RecentlyUsed(const VirtualTextureTile& tile, uint64 frame, uint32 threshold) noexcept {
    return frame - tile.usedFrame <= threshold;
}

} // namespace

Result<void> VirtualTexturePool::Reset(uint32 columns, uint32 rows) noexcept {
    tiles_.Clear();
    free_.Clear();
    columns_ = 0;
    locked_ = 0;
    dirty_ = 0;
    mipBias_ = 0.0f;
    residencyFrame_ = NumericLimits<uint64>::Max();
    crowdedFrame_ = NumericLimits<uint64>::Max();
    if (columns == 0 || rows == 0 || columns > MaxTilesPerAxis || rows > MaxTilesPerAxis ||
        columns * rows < 2) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 count = columns * rows;
    if (auto reserved = free_.TryReserve(count - 1); !reserved) {
        return reserved;
    }

    if (auto sized = tiles_.TryResize(count); !sized) {
        return sized;
    }

    // 작은 번호부터 꺼내도록 거꾸로 넣는다. 자리는 이미 있으므로 실패하지 않는다.
    for (uint32 tile = count - 1; tile > 0; --tile) {
        (void)free_.TryPushBack(tile);
    }

    columns_ = columns;
    return Result<void>::Success();
}

uint32 VirtualTexturePool::TakeFree() noexcept {
    if (free_.IsEmpty()) {
        return NoTile;
    }

    return free_.TryPopBack().Value();
}

uint32 VirtualTexturePool::FindVictim(uint64 frame, uint32 threshold) noexcept {
    if (crowdedFrame_ == frame && threshold >= crowdedThreshold_) {
        return NoTile;
    }

    uint32 victim = NoTile;
    for (uint32 index = 1; index < tiles_.Size(); ++index) {
        const VirtualTextureTile& tile = tiles_[index];
        if (tile.owner.IsNull() || tile.locked || tile.producedFrame == frame ||
            RecentlyUsed(tile, frame, threshold)) {
            continue;
        }

        if (victim == NoTile || tile.usedFrame < tiles_[victim].usedFrame ||
            (tile.usedFrame == tiles_[victim].usedFrame &&
             tile.page.level < tiles_[victim].page.level)) {
            victim = index;
        }
    }

    if (victim == NoTile) {
        crowdedFrame_ = frame;
        crowdedThreshold_ = threshold;
    }

    return victim;
}

void VirtualTexturePool::Assign(uint32 tile, VirtualTextureId owner, const VirtualTexturePage& page,
                                uint64 frame, bool locked) noexcept {
    VirtualTextureTile& entry = tiles_[tile];
    entry = VirtualTextureTile{};
    entry.owner = owner;
    entry.page = page;
    entry.usedFrame = frame;
    entry.producedFrame = frame;
    entry.locked = locked;
    if (locked) {
        ++locked_;
    }
}

void VirtualTexturePool::Release(uint32 tile) noexcept {
    VirtualTextureTile& entry = tiles_[tile];
    if (entry.locked) {
        --locked_;
    }

    if (entry.dirty != VirtualTextureDirty::None) {
        --dirty_;
    }

    entry = VirtualTextureTile{};
    // Reset이 모든 타일의 자리를 잡아 두었으므로 실패하지 않는다.
    (void)free_.TryPushBack(tile);
}

void VirtualTexturePool::MarkDirty(uint32 tile, VirtualTextureDirty dirty, uint64 frame) noexcept {
    VirtualTextureTile& entry = tiles_[tile];
    if (dirty == VirtualTextureDirty::None) {
        return;
    }

    if (entry.dirty == VirtualTextureDirty::None) {
        entry.dirtyFrame = frame;
        ++dirty_;
    } else {
        entry.dirtyFrame = math::Min(entry.dirtyFrame, frame);
    }

    if (dirty > entry.dirty) {
        entry.dirty = dirty;
    }
}

void VirtualTexturePool::MarkProduced(uint32 tile, uint64 frame) noexcept {
    VirtualTextureTile& entry = tiles_[tile];
    if (entry.dirty != VirtualTextureDirty::None) {
        entry.dirty = VirtualTextureDirty::None;
        --dirty_;
    }

    entry.producedFrame = frame;
}

void VirtualTexturePool::UpdateResidency(uint64 frame, uint32 threshold) noexcept {
    if (residencyFrame_ == frame || Capacity() == 0) {
        return;
    }

    residencyFrame_ = frame;
    uint32 visible = 0;
    for (const VirtualTextureTile& tile : tiles_) {
        if (!tile.owner.IsNull() && (tile.locked || RecentlyUsed(tile, frame, threshold))) {
            ++visible;
        }
    }

    const float capacity = static_cast<float>(Capacity());
    if (static_cast<float>(locked_) / capacity > LockedUpperBound) {
        mipBias_ = 0.0f;
        return;
    }

    const float residency = static_cast<float>(visible) / capacity;
    mipBias_ = math::Clamp(mipBias_ + ResidencyAdjustmentRate * (residency - ResidencyBound), 0.0f,
                           ResidencyMaxMipBias);
}

} // namespace rocks::render
