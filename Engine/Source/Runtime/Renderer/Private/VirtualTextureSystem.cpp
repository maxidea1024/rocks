#include <Renderer/VirtualTextureSystem.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualTextureProducer.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

// 원하는 페이지의 키에서 가상 텍스처의 slot이 놓이는 자리다.
constexpr uint32 PageKeyBits = VirtualTexturePageKeyBits;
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

uint32 PageIndex(double value, uint32 count) noexcept {
    return static_cast<uint32>(math::Clamp(value, 0.0, static_cast<double>(count)));
}

// 한 축에서 페이지 하나가 덮는 UV의 역수다. 짧은 축은 level이 올라가면 페이지 하나가 텍스처보다
// 넓어지므로 소수일 수 있다.
double PagesPerUnit(uint32 pages, uint32 level) noexcept {
    return static_cast<double>(pages) / static_cast<double>(1u << level);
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

Result<void> VirtualTextureSystem::ResetPool(VirtualTexturePoolId pool, uint32 columns,
                                             uint32 rows) noexcept {
    VirtualTexturePool* current = pools_.Find(pool.slot);
    if (current == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    for (const Pending& pending : pending_) {
        if (pending.target.pool == pool) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    // 실패해도 지금의 풀이 남도록 새 풀을 다 만든 뒤에 바꾼다.
    VirtualTexturePool replacement(*allocator_);
    if (auto reset = replacement.Reset(columns, rows); !reset) {
        return reset;
    }

    if (!LocksFit(LockedPagesOf(pool), replacement.Capacity())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    *current = Move(replacement);
    for (Texture& texture : textures_) {
        if (texture.desc.pool != pool) {
            continue;
        }

        texture.pages.Clear();
        if (texture.cells.IsActive()) {
            texture.cells.Clear(current->Capacity());
        }

        texture.ready = false;
        if (SceneState* scene = FindScene(texture.desc.scene); scene != nullptr) {
            scene->cleanFeedback = 0;
        }
    }

    return Result<void>::Success();
}

const VirtualTexturePool* VirtualTextureSystem::Pool(VirtualTexturePoolId pool) const noexcept {
    return pools_.Find(pool.slot);
}

uint32 VirtualTextureSystem::LockedPageCount(const VirtualTextureDesc& desc) noexcept {
    return PagesAt(desc.columns, desc.maxLevel) * PagesAt(desc.rows, desc.maxLevel);
}

// 잠글 페이지는 풀의 일부까지만 받는다. 나머지는 움직이는 페이지의 자리다.
bool VirtualTextureSystem::LocksFit(uint64 locked, uint32 capacity) noexcept {
    return static_cast<float>(locked) <=
           static_cast<float>(capacity) * VirtualTexturePool::LockedUpperBound;
}

bool VirtualTextureSystem::LockedPagesFit(const VirtualTextureDesc& desc) const noexcept {
    const VirtualTexturePool* pool = pools_.Find(desc.pool.slot);
    if (pool == nullptr) {
        return false;
    }

    return LocksFit(LockedPagesOf(desc.pool) + LockedPageCount(desc), pool->Capacity());
}

bool VirtualTextureSystem::HasFreeSpace(const RenderSceneId& scene) const noexcept {
    const SceneState* state = FindScene(scene);
    if (state == nullptr) {
        return true;
    }

    for (const VirtualTextureId& id : state->spaces) {
        if (id.IsNull()) {
            return true;
        }
    }

    return false;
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

    const uint32 mostPages =
        desc.isAdaptive ? VirtualTextureMaxPagesPerAxis : VirtualTextureMaxTableSide;
    const bool usesCells = desc.isAdaptive && UsesVirtualTextureCells(desc.columns, desc.rows);
    if (!IsPowerOfTwo(desc.columns) || !IsPowerOfTwo(desc.rows) || desc.columns > mostPages ||
        desc.rows > mostPages ||
        (usesCells &&
         desc.maxLevel < MakeVirtualTextureTableLayout(desc.columns, desc.rows).cellLevels) ||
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

    // 키에서 slot의 자리는 19 bit다. 공간이 장면마다 16개라 넘지 않는다.
    ROCKS_ASSERT(uint64{added.Value().index} >> (64 - PageKeyBits) == 0);
    if (usesCells) {
        const uint32 mostCells = pools_[desc.pool.slot].Capacity();
        auto reset = textures_[added.Value()].cells.Reset(desc.columns, desc.rows, mostCells);
        if (!reset) {
            (void)textures_.TryRemove(added.Value());
            return Out::Failure(reset.Error());
        }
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
    scene->cleanSince = frame;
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

const VirtualTextureCells* VirtualTextureSystem::Cells(VirtualTextureId texture) const noexcept {
    const Texture* entry = textures_.Find(texture.slot);
    return entry != nullptr && entry->cells.IsActive() ? &entry->cells : nullptr;
}

bool VirtualTextureSystem::HasTableChanges(VirtualTextureId texture) const noexcept {
    const Texture* entry = textures_.Find(texture.slot);
    return entry != nullptr &&
           (entry->pages.HasChanges() || (entry->cells.IsActive() && entry->cells.HasChanges()));
}

const VirtualTexturePageMap* VirtualTextureSystem::Pages(VirtualTextureId texture) const noexcept {
    const Texture* entry = textures_.Find(texture.slot);
    return entry != nullptr ? &entry->pages : nullptr;
}

Result<void> VirtualTextureSystem::BuildEdits(VirtualTextureId texture,
                                              VirtualTexturePageTableEdits& out) noexcept {
    Texture* entry = textures_.Find(texture.slot);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    return entry->pages.BuildEdits(PoolOf(*entry).Columns(), out,
                                   entry->cells.IsActive() ? &entry->cells : nullptr);
}

void VirtualTextureSystem::RequestTableRebuild(VirtualTextureId texture) noexcept {
    if (Texture* entry = textures_.Find(texture.slot); entry != nullptr) {
        entry->pages.RequestRebuild();
    }
}

VirtualTextureSystem::PageRange
VirtualTextureSystem::TouchedRange(const VirtualTextureDesc& desc,
                                   const VirtualTextureRegion& region, uint32 level) noexcept {
    using platform::PlatformMath;
    const double columns = PagesPerUnit(desc.columns, level);
    const double rows = PagesPerUnit(desc.rows, level);
    const uint32 countX = PagesAt(desc.columns, level);
    const uint32 countY = PagesAt(desc.rows, level);
    const double reachX = desc.border + region.pageMargin.x;
    const double reachY = desc.border + region.pageMargin.y;
    PageRange range;
    range.firstX = PageIndex(PlatformMath::Floor(region.min.x * columns - reachX), countX);
    range.firstY = PageIndex(PlatformMath::Floor(region.min.y * rows - reachY), countY);
    range.endX = PageIndex(PlatformMath::Floor(region.max.x * columns + reachX) + 1.0, countX);
    range.endY = PageIndex(PlatformMath::Floor(region.max.y * rows + reachY) + 1.0, countY);
    return range;
}

VirtualTextureSystem::PageRange
VirtualTextureSystem::CoveringRange(const VirtualTextureDesc& desc,
                                    const VirtualTextureRegion& region, uint32 level) noexcept {
    using platform::PlatformMath;
    const double columns = PagesPerUnit(desc.columns, level);
    const double rows = PagesPerUnit(desc.rows, level);
    const uint32 countX = PagesAt(desc.columns, level);
    const uint32 countY = PagesAt(desc.rows, level);
    // 넓이가 없는 region도 자기가 놓인 페이지 하나를 덮는다. 먼 쪽 끝에 닿기만 한 것은 마지막
    // 페이지다.
    const auto firstPage = [](double position, uint32 count) noexcept {
        const double end = static_cast<double>(count);
        return position == end ? end - 1.0 : PlatformMath::Floor(position);
    };
    const double firstX = firstPage(region.min.x * columns, countX);
    const double firstY = firstPage(region.min.y * rows, countY);
    PageRange range;
    range.firstX = PageIndex(firstX, countX);
    range.firstY = PageIndex(firstY, countY);
    range.endX =
        PageIndex(math::Max(PlatformMath::Ceil(region.max.x * columns), firstX + 1.0), countX);
    range.endY =
        PageIndex(math::Max(PlatformMath::Ceil(region.max.y * rows), firstY + 1.0), countY);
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
        ranges[level] = TouchedRange(entry->desc, region, level);
    }

    VirtualTexturePool& pool = PoolOf(*entry);
    entry->pages.ForEach([&](const VirtualTexturePage& page, uint32 tile) noexcept {
        if (ranges[page.level].Contains(page)) {
            pool.MarkDirty(tile, dirty, frame);
        }
    });
}

void VirtualTextureSystem::InvalidatePage(VirtualTextureId texture, const VirtualTexturePage& page,
                                          VirtualTextureDirty dirty, uint64 frame) noexcept {
    Texture* const entry = textures_.Find(texture.slot);
    const uint32 tile = entry == nullptr ? VirtualTexturePageMap::NoTile : entry->pages.Find(page);
    if (tile != VirtualTexturePageMap::NoTile && dirty != VirtualTextureDirty::None) {
        PoolOf(*entry).MarkDirty(tile, dirty, frame);
    }
}

void VirtualTextureSystem::SetIncomplete(VirtualTextureId texture, const VirtualTexturePage& page,
                                         bool isIncomplete) noexcept {
    Texture* const entry = textures_.Find(texture.slot);
    const uint32 tile = entry == nullptr ? VirtualTexturePageMap::NoTile : entry->pages.Find(page);
    if (tile != VirtualTexturePageMap::NoTile) {
        PoolOf(*entry).SetIncomplete(tile, isIncomplete);
    }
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

    PreloadState preload(*allocator_);
    preload.texture = texture;
    preload.level = level;
    preload.range = CoveringRange(entry->desc, region, level);
    if (preload.range.Count() == 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 잠글 페이지와 아직 끝나지 않은 다른 미리 부르기의 몫을 뺀다. 넘치면 먼저 만든 것이 끝나기
    // 전에 빠져서 미리 부른 뜻이 없다. 가장 거친 level은 이미 잠글 페이지로 셌다.
    const VirtualTexturePoolId pool = entry->desc.pool;
    const auto pagesOf = [this](const PreloadState& state) noexcept {
        return state.level == textures_[state.texture.slot].desc.maxLevel ? 0 : state.range.Count();
    };
    uint64 needed = pagesOf(preload) + LockedPagesOf(pool);
    for (const PreloadState& other : preloads_) {
        if (textures_[other.texture.slot].desc.pool == pool) {
            needed += pagesOf(other);
        }
    }

    if (needed > pools_[pool.slot].Capacity()) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    if (entry->cells.IsActive() && level < entry->cells.Layout().cellLevels) {
        const uint32 shift = entry->cells.Layout().cellLevels - level;
        for (uint32 y = preload.range.firstY >> shift; y <= (preload.range.endY - 1) >> shift;
             ++y) {
            for (uint32 x = preload.range.firstX >> shift; x <= (preload.range.endX - 1) >> shift;
                 ++x) {
                const uint32 cell = entry->cells.CellOf({level + shift, x, y});
                if (auto pushed = preload.cells.TryPushBack(cell); !pushed) {
                    return Out::Failure(pushed.Error());
                }
            }
        }
    }

    if (auto reserved = preload.remaining.TryReserve(static_cast<usize>(preload.range.Count()));
        !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (uint32 y = preload.range.firstY; y < preload.range.endY; ++y) {
        for (uint32 x = preload.range.firstX; x < preload.range.endX; ++x) {
            (void)preload.remaining.TryPushBack(VirtualTexturePage{level, x, y}.Key());
        }
    }

    auto added = preloads_.TryAdd(Move(preload));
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

    // 가까운 칸은 같은 페이지를 원하는 일이 많다. 사이의 빈 칸을 건너뛰고 이어지는 같은 값을 한
    // 번에 센다.
    cellCounts_.Clear();
    uint32 current = VirtualTextureRequestNone;
    uint32 count = 0;
    const auto flush = [this, &current, &count]() noexcept {
        if (count == 0) {
            return Result<void>::Success();
        }

        auto entry = cellCounts_.FindOrAdd(current, 0u);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        *entry.Value().value += count;
        count = 0;
        return Result<void>::Success();
    };
    for (const uint32 value : cells) {
        if (value == VirtualTextureRequestNone) {
            continue;
        }

        if (value != current) {
            if (auto flushed = flush(); !flushed) {
                state->cleanFeedback = 0;
                return flushed;
            }

            current = value;
        }

        ++count;
    }

    if (auto flushed = flush(); !flushed) {
        state->cleanFeedback = 0;
        return flushed;
    }

    bool clean = true;
    for (const auto cell : cellCounts_) {
        const VirtualTextureRequest request = DecodeVirtualTextureRequest(cell.key);
        const VirtualTextureId id = state->spaces[request.space];
        Texture* texture = textures_.Find(id.slot);
        // 앞 주인의 늦은 피드백과 잘못된 값을 거른다.
        if (texture == nullptr || boardFrame < texture->createdFrame ||
            (!texture->cells.IsActive() && !Covers(texture->desc, request.page))) {
            continue;
        }

        if (!texture->ready) {
            clean = false;
            continue;
        }

        VirtualTexturePage page = request.page;
        if (texture->cells.IsActive()) {
            const auto found =
                texture->cells.AddRequest(request, cell.value, boardFrame, state->cleanSince);
            if (!found) {
                state->cleanFeedback = 0;
                return Result<void>::Failure(found.Error());
            }

            clean = clean && !found.Value().isWaiting;
            page = found.Value().page;
            if (!found.Value().isValid || !Covers(texture->desc, page)) {
                continue;
            }
        }

        clean = clean && texture->pages.Find(page) != VirtualTexturePageMap::NoTile;
        auto wanted = wanted_.FindOrAdd(WantedKeyOf(id, page), uint64{0});
        if (!wanted) {
            state->cleanFeedback = 0;
            return Result<void>::Failure(wanted.Error());
        }

        *wanted.Value().value += cell.value;
    }

    if (!clean) {
        state->cleanFeedback = 0;
    } else if (boardFrame >= state->cleanSince) {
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

Result<void> VirtualTextureSystem::ChangeCells(SceneState& scene,
                                               const VirtualTextureBudget& budget,
                                               uint64 frame) noexcept {
    uint32 remaining = budget.cellChanges;
    Result<void> status = Result<void>::Success();
    bool hasMoved = false;
    for (const VirtualTextureId& id : scene.spaces) {
        Texture* const texture = textures_.Find(id.slot);
        if (texture == nullptr || !texture->cells.IsActive()) {
            continue;
        }

        // 앞 프레임의 그래프가 실패했으면 배치가 이제야 GPU에 닿는다.
        hasMoved = texture->cells.BeginFrame(frame) || hasMoved;
        if (!status) {
            continue;
        }

        const auto used = texture->cells.ApplyRequests(remaining, budget.pageFreeThreshold, frame);
        if (used) {
            remaining -= used.Value();
        } else {
            status = Result<void>::Failure(used.Error());
        }
    }

    // 보이는 칸이 먼저이고 미리 부르기가 남은 몫을 쓴다. 보이는 칸이 계속 거절되어도 미리 부르기는
    // 끝난다. 미리 부르기끼리 자리를 빼앗지 않게, 바라는 칸을 모두 쓴 것으로 적고 나서 키운다.
    const auto cellSize = [](const PreloadState& preload, const Texture& texture) noexcept {
        return texture.cells.Layout().cellLevels - preload.level;
    };
    const auto isMine = [&scene](const Texture& texture) noexcept {
        return texture.desc.scene == scene.scene && texture.ready && texture.cells.IsActive();
    };
    for (const PreloadState& preload : preloads_) {
        Texture& texture = textures_[preload.texture.slot];
        for (usize index = 0; isMine(texture) && index < preload.cells.Size(); ++index) {
            texture.cells.Touch(preload.cells[index], cellSize(preload, texture), frame);
        }
    }

    for (PreloadState& preload : preloads_) {
        Texture& texture = textures_[preload.texture.slot];
        while (isMine(texture) && status && remaining > 0 && !preload.cells.IsEmpty()) {
            const auto changed =
                texture.cells.Grow(preload.cells.TryPopBack().Value(), cellSize(preload, texture),
                                   budget.pageFreeThreshold, frame);
            if (!changed) {
                status = Result<void>::Failure(changed.Error());
            } else if (changed.Value() != VirtualTextureCellChange::None) {
                --remaining;
            }
        }
    }

    for (const VirtualTextureId& id : scene.spaces) {
        const Texture* const texture = textures_.Find(id.slot);
        if (texture == nullptr || !texture->cells.IsActive()) {
            continue;
        }

        const VirtualTextureCells::Counters& counters = texture->cells.FrameCounters();
        statistics_.cells += static_cast<uint32>(texture->cells.Count());
        statistics_.cellsGrown += counters.grown;
        statistics_.cellsShrunk += counters.shrunk;
        statistics_.cellsRefused += counters.refused;
        statistics_.cellTableTexels += texture->cells.Table().Texels();
        statistics_.cellTableTexelsUsed += texture->cells.Table().UsedTexels();
        hasMoved = hasMoved || counters.grown + counters.shrunk > 0;
    }

    // 배치가 바뀌기 전에 그린 판은 자리 잡았다는 증거가 아니다.
    if (hasMoved) {
        RestartCleanFeedback(scene.scene, frame);
    }

    return status;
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
        const VirtualTexturePage page =
            VirtualTexturePage::FromKey(key & ((uint64{1} << PageKeyBits) - 1));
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
        PreloadState* preload = preloads_.FindAt(index);
        if (preload == nullptr) {
            continue;
        }

        const VirtualTextureId id = preload->texture;
        const Texture& texture = textures_[id.slot];
        if (texture.desc.scene != scene || !texture.ready) {
            continue;
        }

        Array<uint64>& remaining = preload->remaining;
        for (usize entry = 0; entry < remaining.Size();) {
            const VirtualTexturePage page = VirtualTexturePage::FromKey(remaining[entry]);
            ++statistics_.requested;
            if (const uint32 tile = texture.pages.Find(page);
                tile != VirtualTexturePageMap::NoTile) {
                VirtualTexturePool& pool = PoolOf(texture);
                pool.Touch(tile, frame);
                if (pool.Tile(tile).isIncomplete) {
                    // 기다리는 것이 끝나 다시 그릴 때까지 놓지 않는다.
                    ++entry;
                } else {
                    (void)remaining.TryRemoveAtSwap(entry);
                }

                continue;
            }

            ++statistics_.missing;
            if (auto added = AddCandidate(id, page, 1); !added) {
                return added;
            }

            ++entry;
        }

        if (remaining.IsEmpty() && preload->cells.IsEmpty()) {
            (void)preloads_.TryRemove(preloads_.HandleAt(index));
        }
    }

    return Result<void>::Success();
}

void VirtualTextureSystem::DropTile(VirtualTexturePool& pool, uint32 tile) noexcept {
    const VirtualTextureTile& entry = pool.Tile(tile);
    Texture& owner = textures_[entry.owner.slot];
    owner.pages.Unmap(entry.page);
    // 드물게 적히는 작은 페이지가 빠졌을 수 있다. 앞의 깨끗한 판은 더는 증거가 아니다.
    if (SceneState* scene = FindScene(owner.desc.scene); scene != nullptr) {
        scene->cleanFeedback = 0;
    }

    pool.Release(tile);
}

bool VirtualTextureSystem::Prepare(const Texture& texture,
                                   const VirtualTexturePage& page) noexcept {
    return texture.desc.producer == nullptr || texture.desc.producer->Prepare(page);
}

Result<VirtualTextureSystem::ProduceOutcome>
VirtualTextureSystem::Produce(VirtualTextureId id, const VirtualTexturePage& page, bool locked,
                              uint32 threshold, uint64 frame) noexcept {
    using Out = Result<ProduceOutcome>;
    Texture& texture = textures_[id.slot];
    // 준비되지 않은 페이지에 자리를 내주려고 있는 타일을 빼면 안 된다.
    if (!Prepare(texture, page)) {
        ++statistics_.pending;
        return Out::Success(ProduceOutcome::Pending);
    }

    VirtualTexturePool& pool = PoolOf(texture);
    // 뒤에서 실패하지 않도록 되돌리는 데 쓸 자리를 먼저 잡는다.
    if (auto reserved = pending_.TryEnsureCapacity(pending_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    uint32 tile = pool.TakeFree();
    if (tile == VirtualTexturePool::NoTile) {
        const uint32 victim = pool.FindVictim(frame, threshold);
        if (victim == VirtualTexturePool::NoTile) {
            ++statistics_.rejected;
            return Out::Success(ProduceOutcome::NoRoom);
        }

        DropTile(pool, victim);
        ++statistics_.evicted;
        tile = pool.TakeFree();
    }

    if (auto mapped = texture.pages.Map(page, tile); !mapped) {
        pool.Release(tile);
        return Out::Failure(mapped.Error());
    }

    pool.Assign(tile, id, page, frame, locked);
    Pending pending;
    pending.target = VirtualTexturePageTarget{id, texture.desc.pool, tile, page};
    pending.mapped = true;
    (void)pending_.TryPushBack(pending);
    ++statistics_.produced;
    return Out::Success(ProduceOutcome::Produced);
}

Result<void> VirtualTextureSystem::Redraw(VirtualTexturePoolId poolId, uint32 tile,
                                          uint64 frame) noexcept {
    VirtualTexturePool& pool = pools_[poolId.slot];
    const VirtualTextureTile& entry = pool.Tile(tile);
    Pending pending;
    pending.target = VirtualTexturePageTarget{entry.owner, poolId, tile, entry.page};
    pending.isIncomplete = entry.isIncomplete;
    pending.dirty = entry.dirty;
    pending.dirtyFrame = entry.dirtyFrame;
    if (entry.dirty == VirtualTextureDirty::None) {
        // 늘 갱신하는 타일이다. 물리면 반쯤 그린 내용일 수 있으므로 다시 그려야 한다.
        pending.dirty = VirtualTextureDirty::Normal;
        pending.dirtyFrame = frame;
    }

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

            // 잠글 페이지가 없으면 텍스처 전체가 보이지 않는다. 이 프레임에 쓴 것만 아니면 뺀다(UE
            // VirtualTextureSystem.cpp:2353).
            const auto outcome = Produce(id, page, true, 0, frame);
            if (!outcome) {
                return Result<void>::Failure(outcome.Error());
            }

            if (outcome.Value() == ProduceOutcome::NoRoom) {
                break;
            }

            remaining -= outcome.Value() == ProduceOutcome::Produced ? 1 : 0;
        }
    }

    return Result<void>::Success();
}

bool VirtualTextureSystem::IsWaitingPreload(VirtualTextureId texture,
                                            const VirtualTexturePage& page) const noexcept {
    for (const PreloadState& preload : preloads_) {
        if (preload.Contains(texture, page)) {
            return true;
        }
    }

    return false;
}

Result<void> VirtualTextureSystem::CollectDirty(const RenderSceneId& scene,
                                                const VirtualTextureBudget& budget,
                                                uint64 frame) noexcept {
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

            // 보이지 않는 타일은 그리지 않고 푼다. 잠근 타일은 돌아갈 조상이 없고, 미리 부른 타일은
            // 아직 보이지 않는 것이 당연하므로 남긴다.
            if (!entry.locked && frame - entry.usedFrame > budget.dirtyKeepFrames &&
                !IsWaitingPreload(entry.owner, entry.page)) {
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
    statistics_.dirty = static_cast<uint32>(dirtyTiles_.Size());
    return Result<void>::Success();
}

Result<void> VirtualTextureSystem::RedrawDirty(uint32 allowance, uint64 frame, usize& next,
                                               uint32& used) noexcept {
    const uint32 limit = used + allowance;
    for (; next < dirtyTiles_.Size() && used < limit; ++next) {
        const DirtyTile& entry = dirtyTiles_[next];
        const VirtualTextureTile& tile = pools_[entry.pool.slot].Tile(entry.tile);
        // 모은 뒤에 새 페이지에 자리를 내준 타일은 기다리지 않는다.
        if (tile.dirty == VirtualTextureDirty::None) {
            --statistics_.dirty;
            continue;
        }

        // 준비될 때까지 옛 내용을 두고 계속 기다린다.
        if (!Prepare(textures_[tile.owner.slot], tile.page)) {
            ++statistics_.pending;
            continue;
        }

        if (auto drawn = Redraw(entry.pool, entry.tile, frame); !drawn) {
            return drawn;
        }

        --statistics_.dirty;
        ++statistics_.redrawn;
        ++used;
    }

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
                // 생산자가 준비하지 못한 것을 넘겨야 다음으로 오래된 것이 차례를 얻는다.
                if (entry.owner == id && entry.dirty == VirtualTextureDirty::None &&
                    frame - entry.usedFrame <= threshold && entry.producedFrame < oldestFrame &&
                    Prepare(*texture, entry.page)) {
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
    SceneState* state = FindScene(scene);
    // 잠글 페이지가 먼저다. 뒤로 미루면 이 프레임에 쓴 타일이 자리를 모두 막는다.
    if (auto locked = ProduceLocked(*state, budget, frame); !locked) {
        return locked;
    }

    if (auto changed = ChangeCells(*state, budget, frame); !changed) {
        return changed;
    }

    if (auto collected = CollectRequests(scene, frame); !collected) {
        return collected;
    }

    if (auto collected = CollectPreloads(scene, frame); !collected) {
        return collected;
    }

    if (auto collected = CollectDirty(scene, budget, frame); !collected) {
        return collected;
    }

    // 다시 그리기가 예산을 먼저 쓴다. 새 페이지를 기다리면 그 몫으로 하나를 남긴다.
    const uint32 reserved = budget.pages >= 2 && !candidates_.IsEmpty() ? 1 : 0;
    usize nextDirty = 0;
    uint32 used = 0;
    if (auto drawn = RedrawDirty(budget.pages - reserved, frame, nextDirty, used); !drawn) {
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

        const auto outcome =
            Produce(candidate.texture, candidate.page, false, budget.pageFreeThreshold, frame);
        if (!outcome) {
            return Result<void>::Failure(outcome.Error());
        }

        used += outcome.Value() == ProduceOutcome::Produced ? 1 : 0;
    }

    // 자리가 없거나 생산자가 준비하지 못해 쓰지 못한 몫은 다시 그리기로 돌아간다.
    if (auto drawn = RedrawDirty(budget.pages - used, frame, nextDirty, used); !drawn) {
        return drawn;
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
    SceneState* state = FindScene(scene);
    if (state == nullptr) {
        return Result<void>::Success();
    }

    state->updatedPages = 0;
    // 앞부분에는 같은 그래프에서 먼저 Update한 다른 장면의 것이 있을 수 있다.
    const usize first = pending_.Size();
    Result<void> selected = Select(scene, budget, frame);
    if (selected) {
        selected = targets.TryReserve(pending_.Size() - first);
    }

    // 물리면서 풀린 페이지는 맵의 변화로 남는다. BuildEdits가 테이블을 맞춘다.
    if (!selected) {
        while (pending_.Size() > first) {
            Abandon(pending_.TryPopBack().Value());
        }

        return selected;
    }

    state->updatedPages = statistics_.produced + statistics_.redrawn;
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
        pool.SetIncomplete(pending.target.tile, pending.isIncomplete);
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
    SceneState* state = FindScene(scene);
    if (state == nullptr) {
        return;
    }

    state->drawnPages += succeeded ? state->updatedPages : 0;
    state->updatedPages = 0;
    for (const VirtualTextureId& id : state->spaces) {
        Texture* texture = textures_.Find(id.slot);
        if (texture == nullptr) {
            continue;
        }

        if (!succeeded) {
            texture->pages.RequestRebuild();
            if (texture->cells.IsActive()) {
                texture->cells.Fail();
            }

            continue;
        }

        texture->pages.ClearChanges();
        if (texture->cells.IsActive()) {
            texture->cells.ClearChanges();
        }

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

void VirtualTextureSystem::RestartCleanFeedback(const RenderSceneId& scene, uint64 frame) noexcept {
    if (SceneState* state = FindScene(scene); state != nullptr) {
        state->cleanSince = math::Max(state->cleanSince, frame);
        state->cleanFeedback = 0;
    }
}

uint32 VirtualTextureSystem::CleanFeedbackCount(const RenderSceneId& scene) const noexcept {
    const SceneState* state = FindScene(scene);
    return state != nullptr ? state->cleanFeedback : 0;
}

uint64 VirtualTextureSystem::DrawnPageCount(const RenderSceneId& scene) const noexcept {
    const SceneState* state = FindScene(scene);
    return state != nullptr ? state->drawnPages : 0;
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
