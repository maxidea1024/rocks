#include <Renderer/VirtualTextureSystem.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

constexpr uint32 PageKeyBits = 32;
// 조상이 요청보다 멀 때 함께 부르는 페이지는 조상보다 이만큼 자세하다(UE
// VirtualTextureSystem.cpp의 prefetch).
constexpr uint32 PrefetchLevels = 2;

bool IsPowerOfTwo(uint32 value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

uint64 WantedKeyOf(VirtualTextureId texture, const VirtualTexturePage& page) noexcept {
    return (uint64{texture.slot.index} << PageKeyBits) | page.Key();
}

// level에서 한 축의 페이지 수다. 짧은 축은 하나에서 멈춘다.
uint32 PagesAt(uint32 pages, uint32 level) noexcept {
    return math::Max(pages >> level, 1u);
}

// 한 축에서 [low, high]에 닿는 페이지의 구간이다. pages는 level에서의 (소수일 수 있는) 페이지 수,
// count는 실제로 있는 수다.
void AxisRange(float low, float high, float pages, float border, uint32 count, uint32& first,
               uint32& end) noexcept {
    const float limit = static_cast<float>(count);
    first = static_cast<uint32>(
        math::Clamp(platform::PlatformMath::Floor(low * pages - border), 0.0f, limit));
    end = static_cast<uint32>(
        math::Clamp(platform::PlatformMath::Floor(high * pages + border) + 1.0f, 0.0f, limit));
}

} // namespace

VirtualTextureSystem::VirtualTextureSystem(Allocator& allocator) noexcept
    : allocator_(&allocator), pools_(allocator), textures_(allocator), preloads_(allocator),
      scenes_(allocator), wanted_(allocator), cellCounts_(allocator), wantedKeys_(allocator),
      candidates_(allocator), candidateOfKey_(allocator), dirtyTiles_(allocator),
      pending_(allocator) {
}

Result<VirtualTexturePoolId> VirtualTextureSystem::AddPool(uint32 columns, uint32 rows) noexcept {
    VirtualTexturePool pool(*allocator_);
    if (auto reset = pool.Reset(columns, rows); !reset) {
        return Result<VirtualTexturePoolId>::Failure(reset.Error());
    }

    auto added = pools_.TryAdd(Move(pool));
    if (!added) {
        return Result<VirtualTexturePoolId>::Failure(added.Error());
    }

    return Result<VirtualTexturePoolId>::Success(VirtualTexturePoolId{added.Value()});
}

Result<void> VirtualTextureSystem::RemovePool(VirtualTexturePoolId pool) noexcept {
    if (!pools_.IsValid(pool.slot)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    for (const Texture& texture : textures_) {
        if (texture.desc.pool == pool) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return pools_.TryRemove(pool.slot);
}

const VirtualTexturePool* VirtualTextureSystem::Pool(VirtualTexturePoolId pool) const noexcept {
    return pools_.Find(pool.slot);
}

uint32 VirtualTextureSystem::LockedPageCount(const VirtualTextureDesc& desc) noexcept {
    return PagesAt(desc.columns, desc.maxLevel) * PagesAt(desc.rows, desc.maxLevel);
}

bool VirtualTextureSystem::LockedPagesFit(const VirtualTextureDesc& desc) const noexcept {
    const VirtualTexturePool* pool = pools_.Find(desc.pool.slot);
    if (pool == nullptr) {
        return false;
    }

    const uint64 locked = LockedPagesOf(desc.pool) + LockedPageCount(desc);
    return static_cast<float>(locked) <=
           static_cast<float>(pool->Capacity()) * VirtualTexturePool::LockedUpperBound;
}

uint64 VirtualTextureSystem::LockedPagesOf(VirtualTexturePoolId pool) const noexcept {
    uint64 count = 0;
    for (const Texture& texture : textures_) {
        if (texture.desc.pool == pool) {
            count += LockedPageCount(texture.desc);
        }
    }

    return count;
}

Result<VirtualTextureId> VirtualTextureSystem::Add(const VirtualTextureDesc& desc,
                                                   uint64 frame) noexcept {
    using Out = Result<VirtualTextureId>;
    if (!pools_.IsValid(desc.pool.slot)) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    if (!IsPowerOfTwo(desc.columns) || !IsPowerOfTwo(desc.rows) ||
        desc.columns > VirtualTextureMaxPagesPerAxis || desc.rows > VirtualTextureMaxPagesPerAxis ||
        desc.maxLevel > FloorLog2(math::Max(desc.columns, desc.rows)) || !(desc.border >= 0.0f) ||
        !LockedPagesFit(desc)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    SceneState* scene = FindScene(desc.scene);
    if (scene == nullptr) {
        if (auto reserved = scenes_.TryReserve(scenes_.Size() + 1); !reserved) {
            return Out::Failure(reserved.Error());
        }
    }

    uint32 space = 0;
    while (scene != nullptr && space < VirtualTextureSpaceCount && !scene->spaces[space].IsNull()) {
        ++space;
    }

    if (space == VirtualTextureSpaceCount) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    auto added = textures_.TryEmplace(*allocator_, desc);
    if (!added) {
        return Out::Failure(added.Error());
    }

    if (scene == nullptr) {
        // 자리는 앞에서 잡았으므로 실패하지 않는다.
        SceneState created;
        created.scene = desc.scene;
        (void)scenes_.TryPushBack(created);
        scene = &scenes_[scenes_.Size() - 1];
    }

    Texture& texture = textures_[added.Value()];
    texture.createdFrame = frame;
    texture.space = space;
    const VirtualTextureId id{added.Value()};
    scene->spaces[space] = id;
    scene->addedFrame = frame;
    scene->cleanFeedback = 0;
    return Out::Success(id);
}

void VirtualTextureSystem::Remove(VirtualTextureId texture) noexcept {
    Texture* entry = textures_.Find(texture.slot);
    if (entry == nullptr) {
        return;
    }

    VirtualTexturePool& pool = PoolOf(*entry);
    entry->pages.ForEach(
        [&pool](const VirtualTexturePage&, uint32 tile) noexcept { pool.Release(tile); });
    for (usize index = 0; index < preloads_.SlotCount(); ++index) {
        const PreloadState* preload = preloads_.FindAt(index);
        if (preload != nullptr && preload->texture == texture) {
            (void)preloads_.TryRemove(preloads_.HandleAt(index));
        }
    }

    for (usize index = 0; index < scenes_.Size(); ++index) {
        SceneState& scene = scenes_[index];
        if (scene.scene != entry->desc.scene) {
            continue;
        }

        scene.spaces[entry->space] = VirtualTextureId{};
        bool empty = true;
        for (const VirtualTextureId& other : scene.spaces) {
            empty = empty && other.IsNull();
        }

        if (empty) {
            (void)scenes_.TryRemoveAtSwap(index);
        }

        break;
    }

    (void)textures_.TryRemove(texture.slot);
}

bool VirtualTextureSystem::IsReady(VirtualTextureId texture) const noexcept {
    const Texture* entry = textures_.Find(texture.slot);
    return entry != nullptr && entry->ready;
}

uint32 VirtualTextureSystem::Space(VirtualTextureId texture) const noexcept {
    return textures_[texture.slot].space;
}

const VirtualTexturePageMap* VirtualTextureSystem::Pages(VirtualTextureId texture) const noexcept {
    const Texture* entry = textures_.Find(texture.slot);
    return entry != nullptr ? &entry->pages : nullptr;
}

void VirtualTextureSystem::RequestTableRebuild(VirtualTextureId texture) noexcept {
    if (Texture* entry = textures_.Find(texture.slot); entry != nullptr) {
        entry->pages.RequestRebuild();
    }
}

VirtualTextureSystem::PageRange VirtualTextureSystem::RangeOf(const VirtualTextureDesc& desc,
                                                              const VirtualTextureRegion& region,
                                                              uint32 level, float border) noexcept {
    PageRange range;
    // 짧은 축은 level이 올라가면 페이지 하나가 텍스처보다 넓어진다. 그래서 소수로 나눈다.
    const float scale = 1.0f / static_cast<float>(1u << level);
    AxisRange(region.min.x, region.max.x, static_cast<float>(desc.columns) * scale, border,
              PagesAt(desc.columns, level), range.firstX, range.endX);
    AxisRange(region.min.y, region.max.y, static_cast<float>(desc.rows) * scale, border,
              PagesAt(desc.rows, level), range.firstY, range.endY);
    range.endX = math::Max(range.endX, range.firstX);
    range.endY = math::Max(range.endY, range.firstY);
    return range;
}

bool VirtualTextureSystem::Covers(const VirtualTextureDesc& desc,
                                  const VirtualTexturePage& page) noexcept {
    return page.level <= desc.maxLevel && page.x < PagesAt(desc.columns, page.level) &&
           page.y < PagesAt(desc.rows, page.level);
}

void VirtualTextureSystem::Invalidate(VirtualTextureId texture, const VirtualTextureRegion& region,
                                      VirtualTextureDirty dirty, uint64 frame) noexcept {
    Texture* entry = textures_.Find(texture.slot);
    // NaN인 region도 여기서 걸린다.
    if (entry == nullptr || dirty == VirtualTextureDirty::None || !(region.min.x <= region.max.x) ||
        !(region.min.y <= region.max.y)) {
        return;
    }

    PageRange ranges[VirtualTextureMaxLevel + 1];
    for (uint32 level = 0; level <= entry->desc.maxLevel; ++level) {
        ranges[level] = RangeOf(entry->desc, region, level, entry->desc.border);
    }

    VirtualTexturePool& pool = PoolOf(*entry);
    entry->pages.ForEach([&](const VirtualTexturePage& page, uint32 tile) noexcept {
        const PageRange& range = ranges[page.level];
        if (page.x >= range.firstX && page.x < range.endX && page.y >= range.firstY &&
            page.y < range.endY) {
            pool.MarkDirty(tile, dirty, frame);
        }
    });
}

Result<VirtualTexturePreloadId> VirtualTextureSystem::Preload(VirtualTextureId texture,
                                                              const VirtualTextureRegion& region,
                                                              uint32 level) noexcept {
    using Out = Result<VirtualTexturePreloadId>;
    const Texture* entry = textures_.Find(texture.slot);
    if (entry == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    if (level > entry->desc.maxLevel || !(region.min.x <= region.max.x) ||
        !(region.min.y <= region.max.y)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    PreloadState preload;
    preload.texture = texture;
    preload.level = level;
    // 페이지는 자기 테두리를 갖고 있으므로 이웃 페이지까지 부르지 않는다.
    preload.range = RangeOf(entry->desc, region, level, 0.0f);
    if (preload.range.Count() == 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 잠글 페이지와 아직 끝나지 않은 다른 미리 부르기의 몫을 뺀다. 함께 넘치면 서로 자리를 붙잡아
    // 끝나지 않는다.
    const VirtualTexturePoolId pool = entry->desc.pool;
    uint64 needed = preload.range.Count() + LockedPagesOf(pool);
    for (const PreloadState& other : preloads_) {
        if (textures_[other.texture.slot].desc.pool == pool) {
            needed += other.range.Count();
        }
    }

    if (needed > pools_[pool.slot].Capacity()) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    auto added = preloads_.TryAdd(preload);
    if (!added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(VirtualTexturePreloadId{added.Value()});
}

void VirtualTextureSystem::CancelPreload(VirtualTexturePreloadId preload) noexcept {
    if (preloads_.IsValid(preload.slot)) {
        (void)preloads_.TryRemove(preload.slot);
    }
}

VirtualTextureSystem::SceneState*
VirtualTextureSystem::FindScene(const RenderSceneId& scene) noexcept {
    for (SceneState& state : scenes_) {
        if (state.scene == scene) {
            return &state;
        }
    }

    return nullptr;
}

const VirtualTextureSystem::SceneState*
VirtualTextureSystem::FindScene(const RenderSceneId& scene) const noexcept {
    for (const SceneState& state : scenes_) {
        if (state.scene == scene) {
            return &state;
        }
    }

    return nullptr;
}

Result<void> VirtualTextureSystem::AddFeedback(const RenderSceneId& scene, Span<const uint32> cells,
                                               uint64 boardFrame) noexcept {
    SceneState* state = FindScene(scene);
    if (state == nullptr) {
        return Result<void>::Success();
    }

    // 이웃한 칸은 같은 페이지를 원하는 일이 많다. 이어지는 같은 값은 한 번에 센다.
    cellCounts_.Clear();
    for (usize index = 0; index < cells.Size();) {
        const uint32 value = cells[index];
        uint32 count = 0;
        while (index < cells.Size() && cells[index] == value) {
            ++count;
            ++index;
        }

        if (value == VirtualTextureRequestNone) {
            continue;
        }

        auto entry = cellCounts_.FindOrAdd(value, 0u);
        if (!entry) {
            state->cleanFeedback = 0;
            return Result<void>::Failure(entry.Error());
        }

        *entry.Value().value += count;
    }

    bool clean = true;
    for (const auto cell : cellCounts_) {
        const VirtualTextureRequest request = DecodeVirtualTextureRequest(cell.key);
        const VirtualTextureId id = state->spaces[request.space];
        const Texture* texture = textures_.Find(id.slot);
        // 앞 주인의 늦은 피드백과 잘못된 값을 거른다.
        if (texture == nullptr || boardFrame < texture->createdFrame ||
            !Covers(texture->desc, request.page)) {
            continue;
        }

        if (!texture->ready) {
            clean = false;
            continue;
        }

        clean = clean && texture->pages.Find(request.page) != VirtualTexturePageMap::NoTile;
        auto wanted = wanted_.FindOrAdd(WantedKeyOf(id, request.page), uint64{0});
        if (!wanted) {
            state->cleanFeedback = 0;
            return Result<void>::Failure(wanted.Error());
        }

        *wanted.Value().value += cell.value;
    }

    if (!clean) {
        state->cleanFeedback = 0;
    } else if (boardFrame >= state->addedFrame) {
        ++state->cleanFeedback;
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::AddCandidate(VirtualTextureId texture,
                                                const VirtualTexturePage& page,
                                                uint64 count) noexcept {
    auto entry = candidateOfKey_.FindOrAdd(WantedKeyOf(texture, page),
                                           static_cast<uint32>(candidates_.Size()));
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    const uint32 index = *entry.Value().value;
    if (index == candidates_.Size()) {
        Candidate candidate;
        candidate.texture = texture;
        candidate.page = page;
        candidate.priority = textures_[texture.slot].desc.priority;
        if (auto pushed = candidates_.TryPushBack(candidate); !pushed) {
            return pushed;
        }
    }

    candidates_[index].count += count;
    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::CollectRequests(const RenderSceneId& scene,
                                                   uint64 frame) noexcept {
    wantedKeys_.Clear();
    for (const auto wanted : wanted_) {
        const usize slot = static_cast<usize>(wanted.key >> PageKeyBits);
        const Texture* texture = textures_.FindAt(slot);
        // 없어진 가상 텍스처의 요청은 아래에서 버린다.
        if (texture != nullptr && texture->desc.scene != scene) {
            continue;
        }

        if (auto pushed = wantedKeys_.TryPushBack(wanted.key); !pushed) {
            return pushed;
        }
    }

    wantedKeys_.Sort();
    for (const uint64 key : wantedKeys_) {
        const uint64 count = *wanted_.Find(key);
        (void)wanted_.Erase(key);
        const VirtualTextureId id{textures_.HandleAt(static_cast<usize>(key >> PageKeyBits))};
        if (id.IsNull()) {
            continue;
        }

        Texture& texture = textures_[id.slot];
        const VirtualTexturePage page = VirtualTexturePage::FromKey(static_cast<uint32>(key));
        // 요청한 뒤에 slot의 주인이 바뀌었을 수 있다.
        if (!Covers(texture.desc, page)) {
            continue;
        }

        ++statistics_.requested;
        VirtualTexturePage nearest;
        const uint32 tile = texture.pages.FindNearest(page, nearest);
        if (tile == VirtualTexturePageMap::NoTile) {
            continue;
        }

        PoolOf(texture).Touch(tile, frame);
        if (nearest == page) {
            continue;
        }

        ++statistics_.missing;
        if (auto added = AddCandidate(id, page, count); !added) {
            return added;
        }

        if (nearest.level > page.level + PrefetchLevels) {
            if (auto added =
                    AddCandidate(id, page.AncestorAt(nearest.level - PrefetchLevels), count);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::CollectPreloads(const RenderSceneId& scene,
                                                   uint64 frame) noexcept {
    for (usize index = 0; index < preloads_.SlotCount(); ++index) {
        const PreloadState* preload = preloads_.FindAt(index);
        if (preload == nullptr) {
            continue;
        }

        const VirtualTextureId id = preload->texture;
        Texture& texture = textures_[id.slot];
        if (texture.desc.scene != scene || !texture.ready) {
            continue;
        }

        VirtualTexturePool& pool = PoolOf(texture);
        bool complete = true;
        for (uint32 y = preload->range.firstY; y < preload->range.endY; ++y) {
            for (uint32 x = preload->range.firstX; x < preload->range.endX; ++x) {
                const VirtualTexturePage page{preload->level, x, y};
                ++statistics_.requested;
                const uint32 tile = texture.pages.Find(page);
                if (tile != VirtualTexturePageMap::NoTile) {
                    pool.Touch(tile, frame);
                    continue;
                }

                complete = false;
                ++statistics_.missing;
                if (auto added = AddCandidate(id, page, 1); !added) {
                    return added;
                }
            }
        }

        if (complete) {
            (void)preloads_.TryRemove(preloads_.HandleAt(index));
        }
    }

    return Result<void>::Success();
}

void VirtualTextureSystem::DropTile(VirtualTexturePool& pool, uint32 tile) noexcept {
    const VirtualTextureTile& entry = pool.Tile(tile);
    textures_[entry.owner.slot].pages.Unmap(entry.page);
    pool.Release(tile);
}

Result<void> VirtualTextureSystem::Produce(VirtualTextureId id, const VirtualTexturePage& page,
                                           bool locked, uint32 threshold, uint64 frame,
                                           bool& produced) noexcept {
    produced = false;
    Texture& texture = textures_[id.slot];
    VirtualTexturePool& pool = PoolOf(texture);
    // 뒤에서 실패하지 않도록 되돌리는 데 쓸 자리를 먼저 잡는다.
    if (auto reserved = pending_.TryReserve(pending_.Size() + 1); !reserved) {
        return reserved;
    }

    uint32 tile = pool.TakeFree();
    if (tile == VirtualTexturePool::NoTile) {
        const uint32 victim = pool.FindVictim(frame, threshold);
        if (victim == VirtualTexturePool::NoTile) {
            ++statistics_.rejected;
            return Result<void>::Success();
        }

        DropTile(pool, victim);
        ++statistics_.evicted;
        tile = pool.TakeFree();
    }

    if (auto mapped = texture.pages.Map(page, tile); !mapped) {
        pool.Release(tile);
        return mapped;
    }

    pool.Assign(tile, id, page, frame, locked);
    Pending pending;
    pending.target = VirtualTexturePageTarget{id, texture.desc.pool, tile, page};
    pending.mapped = true;
    (void)pending_.TryPushBack(pending);
    ++statistics_.produced;
    produced = true;
    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::Redraw(VirtualTexturePoolId poolId, uint32 tile,
                                          uint64 frame) noexcept {
    VirtualTexturePool& pool = pools_[poolId.slot];
    const VirtualTextureTile& entry = pool.Tile(tile);
    Pending pending;
    pending.target = VirtualTexturePageTarget{entry.owner, poolId, tile, entry.page};
    pending.dirty = entry.dirty;
    pending.dirtyFrame = entry.dirtyFrame;
    if (auto pushed = pending_.TryPushBack(pending); !pushed) {
        return pushed;
    }

    pool.MarkProduced(tile, frame);
    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::ProduceLocked(const SceneState& scene,
                                                 const VirtualTextureBudget& budget,
                                                 uint64 frame) noexcept {
    uint32 remaining = budget.lockedPages;
    for (const VirtualTextureId& id : scene.spaces) {
        const Texture* texture = textures_.Find(id.slot);
        if (texture == nullptr || texture->ready) {
            continue;
        }

        const uint32 level = texture->desc.maxLevel;
        const uint32 columns = PagesAt(texture->desc.columns, level);
        const uint32 count = columns * PagesAt(texture->desc.rows, level);
        for (uint32 index = 0; index < count && remaining > 0; ++index) {
            const VirtualTexturePage page{level, index % columns, index / columns};
            if (texture->pages.Find(page) != VirtualTexturePageMap::NoTile) {
                continue;
            }

            bool produced = false;
            if (auto result = Produce(id, page, true, budget.pageFreeThreshold, frame, produced);
                !result) {
                return result;
            }

            if (!produced) {
                break;
            }

            --remaining;
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::RedrawDirty(const RenderSceneId& scene,
                                               const VirtualTextureBudget& budget, uint32 allowance,
                                               uint64 frame, uint32& used) noexcept {
    used = 0;
    dirtyTiles_.Clear();
    for (usize index = 0; index < pools_.SlotCount(); ++index) {
        VirtualTexturePool* pool = pools_.FindAt(index);
        if (pool == nullptr || pool->DirtyCount() == 0) {
            continue;
        }

        const VirtualTexturePoolId id{pools_.HandleAt(index)};
        for (uint32 tile = 1; tile <= pool->Capacity(); ++tile) {
            const VirtualTextureTile& entry = pool->Tile(tile);
            if (entry.dirty == VirtualTextureDirty::None ||
                textures_[entry.owner.slot].desc.scene != scene) {
                continue;
            }

            // 보이지 않는 타일은 그리지 않고 푼다. 잠근 타일은 돌아갈 조상이 없으므로 남긴다.
            if (!entry.locked && frame - entry.usedFrame > budget.dirtyKeepFrames) {
                DropTile(*pool, tile);
                ++statistics_.dropped;
                continue;
            }

            if (auto pushed =
                    dirtyTiles_.TryPushBack(DirtyTile{id, tile, entry.dirtyFrame, entry.dirty});
                !pushed) {
                return pushed;
            }
        }
    }

    dirtyTiles_.Sort([](const DirtyTile& left, const DirtyTile& right) noexcept {
        if (left.dirty != right.dirty) {
            return left.dirty > right.dirty;
        }

        if (left.since != right.since) {
            return left.since < right.since;
        }

        if (left.pool.slot.index != right.pool.slot.index) {
            return left.pool.slot.index < right.pool.slot.index;
        }

        return left.tile < right.tile;
    });
    const uint32 count = static_cast<uint32>(dirtyTiles_.Size());
    for (; used < math::Min(count, allowance); ++used) {
        if (auto drawn = Redraw(dirtyTiles_[used].pool, dirtyTiles_[used].tile, frame); !drawn) {
            return drawn;
        }

        ++statistics_.redrawn;
    }

    statistics_.dirty = count - used;
    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::RedrawContinuous(const SceneState& scene, uint32 allowance,
                                                    uint32 threshold, uint64 frame) noexcept {
    for (uint32 round = 0; round < allowance; ++round) {
        VirtualTexturePoolId oldestPool;
        uint32 oldestTile = VirtualTexturePool::NoTile;
        uint64 oldestFrame = frame;
        for (const VirtualTextureId& id : scene.spaces) {
            const Texture* texture = textures_.Find(id.slot);
            if (texture == nullptr || !texture->ready || !texture->desc.continuousUpdate) {
                continue;
            }

            const VirtualTexturePool& pool = pools_[texture->desc.pool.slot];
            for (uint32 tile = 1; tile <= pool.Capacity(); ++tile) {
                const VirtualTextureTile& entry = pool.Tile(tile);
                // 다시 그릴 타일은 앞에서 다뤘고, 이 프레임에 그린 타일은 oldestFrame이 거른다.
                if (entry.owner == id && entry.dirty == VirtualTextureDirty::None &&
                    frame - entry.usedFrame <= threshold && entry.producedFrame < oldestFrame) {
                    oldestPool = texture->desc.pool;
                    oldestTile = tile;
                    oldestFrame = entry.producedFrame;
                }
            }
        }

        if (oldestTile == VirtualTexturePool::NoTile) {
            break;
        }

        if (auto drawn = Redraw(oldestPool, oldestTile, frame); !drawn) {
            return drawn;
        }

        ++statistics_.continuous;
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::Select(const RenderSceneId& scene,
                                          const VirtualTextureBudget& budget,
                                          uint64 frame) noexcept {
    const SceneState* state = FindScene(scene);
    if (auto collected = CollectRequests(scene, frame); !collected) {
        return collected;
    }

    if (auto collected = CollectPreloads(scene, frame); !collected) {
        return collected;
    }

    if (auto locked = ProduceLocked(*state, budget, frame); !locked) {
        return locked;
    }

    // 다시 그리기가 예산을 먼저 쓴다. 새 페이지를 기다리면 그 몫으로 하나를 남긴다.
    const uint32 reserved = budget.pages >= 2 && !candidates_.IsEmpty() ? 1 : 0;
    uint32 used = 0;
    if (auto drawn = RedrawDirty(scene, budget, budget.pages - reserved, frame, used); !drawn) {
        return drawn;
    }

    for (Candidate& candidate : candidates_) {
        candidate.score = candidate.count * (1 + candidate.page.level);
    }

    candidates_.Sort([](const Candidate& left, const Candidate& right) noexcept {
        if (left.priority != right.priority) {
            return left.priority > right.priority;
        }

        if (left.score != right.score) {
            return left.score > right.score;
        }

        return WantedKeyOf(left.texture, left.page) < WantedKeyOf(right.texture, right.page);
    });
    for (const Candidate& candidate : candidates_) {
        if (used >= budget.pages) {
            break;
        }

        bool produced = false;
        if (auto result = Produce(candidate.texture, candidate.page, false,
                                  budget.pageFreeThreshold, frame, produced);
            !result) {
            return result;
        }

        used += produced ? 1 : 0;
    }

    return RedrawContinuous(*state, math::Min(budget.pages - used, budget.continuousUpdates),
                            budget.pageFreeThreshold, frame);
}

Result<void> VirtualTextureSystem::Update(const RenderSceneId& scene,
                                          const VirtualTextureBudget& budget, uint64 frame,
                                          Array<VirtualTexturePageTarget>& targets) noexcept {
    targets.Clear();
    candidates_.Clear();
    candidateOfKey_.Clear();
    statistics_ = VirtualTextureStatistics{};
    if (FindScene(scene) == nullptr) {
        return Result<void>::Success();
    }

    // 앞부분에는 같은 그래프에서 먼저 Update한 다른 장면의 것이 있을 수 있다.
    const usize first = pending_.Size();
    Result<void> selected = Select(scene, budget, frame);
    if (selected) {
        selected = targets.TryReserve(pending_.Size() - first);
    }

    if (!selected) {
        while (pending_.Size() > first) {
            Abandon(pending_.TryPopBack().Value());
        }

        return selected;
    }

    for (usize index = first; index < pending_.Size(); ++index) {
        (void)targets.TryPushBack(pending_[index].target);
    }

    for (usize index = 0; index < pools_.SlotCount(); ++index) {
        if (VirtualTexturePool* pool = pools_.FindAt(index); pool != nullptr) {
            pool->UpdateResidency(frame, budget.pageFreeThreshold);
        }
    }

    return Result<void>::Success();
}

void VirtualTextureSystem::Abandon(const Pending& pending) noexcept {
    VirtualTexturePool& pool = pools_[pending.target.pool.slot];
    if (pending.mapped) {
        DropTile(pool, pending.target.tile);
    } else {
        pool.MarkDirty(pending.target.tile, pending.dirty, pending.dirtyFrame);
    }
}

void VirtualTextureSystem::Complete(const RenderSceneId& scene, bool succeeded) noexcept {
    usize kept = 0;
    for (usize index = 0; index < pending_.Size(); ++index) {
        const Pending pending = pending_[index];
        const Texture* texture = textures_.Find(pending.target.texture.slot);
        // Update와 Complete 사이에 없어진 가상 텍스처의 타일은 이미 비었다.
        if (texture == nullptr) {
            continue;
        }

        if (texture->desc.scene != scene) {
            pending_[kept] = pending;
            ++kept;
        } else if (!succeeded) {
            Abandon(pending);
        }
    }

    // 줄이기만 하므로 실패하지 않는다.
    (void)pending_.TryResize(kept);
    const SceneState* state = FindScene(scene);
    if (state == nullptr) {
        return;
    }

    for (const VirtualTextureId& id : state->spaces) {
        Texture* texture = textures_.Find(id.slot);
        if (texture == nullptr) {
            continue;
        }

        if (!succeeded) {
            texture->pages.RequestRebuild();
            continue;
        }

        texture->pages.ClearChanges();
        if (texture->ready) {
            continue;
        }

        const uint32 level = texture->desc.maxLevel;
        const uint32 columns = PagesAt(texture->desc.columns, level);
        const uint32 count = columns * PagesAt(texture->desc.rows, level);
        bool ready = true;
        for (uint32 index = 0; index < count && ready; ++index) {
            ready =
                texture->pages.Find(VirtualTexturePage{level, index % columns, index / columns}) !=
                VirtualTexturePageMap::NoTile;
        }

        texture->ready = ready;
    }
}

uint32 VirtualTextureSystem::CleanFeedbackCount(const RenderSceneId& scene) const noexcept {
    const SceneState* state = FindScene(scene);
    return state != nullptr ? state->cleanFeedback : 0;
}

bool VirtualTextureSystem::IsSettled(const RenderSceneId& scene,
                                     uint32 cleanBoards) const noexcept {
    const SceneState* state = FindScene(scene);
    if (state == nullptr) {
        return true;
    }

    if (state->cleanFeedback < cleanBoards) {
        return false;
    }

    for (const VirtualTextureId& id : state->spaces) {
        const Texture* texture = textures_.Find(id.slot);
        if (texture == nullptr) {
            continue;
        }

        if (!texture->ready) {
            return false;
        }

        for (const VirtualTextureTile& tile : pools_[texture->desc.pool.slot].Tiles()) {
            if (tile.owner == id && tile.dirty != VirtualTextureDirty::None) {
                return false;
            }
        }
    }

    for (const PreloadState& preload : preloads_) {
        if (textures_[preload.texture.slot].desc.scene == scene) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::render
