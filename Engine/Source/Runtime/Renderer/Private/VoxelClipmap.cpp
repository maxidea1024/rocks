#include <Renderer/VoxelClipmap.h>

#include <Core/Math/MathUtility.h>

#include "VoxelPageMath.h"

namespace rocks::render {

namespace {

// 아직 만들지 않은 페이지가 먼저 쓰는 예산의 몫이다(1 ÷ 값, 올림).
constexpr uint32 UnbuiltShareDivisor = 2;

// 단계 level 창과 겹친 페이지 범위다(비면 min > max인 축이 있다).
struct PageRange {
    IntVec3 min;
    IntVec3 max;
};

PageRange RangeOf(const Vec3d& min, const Vec3d& max, double size, const IntVec3& origin,
                  int32 pages) noexcept {
    return PageRange{IntVec3(math::Max(VoxelFloorDiv(min.x, size), origin.x),
                             math::Max(VoxelFloorDiv(min.y, size), origin.y),
                             math::Max(VoxelFloorDiv(min.z, size), origin.z)),
                     IntVec3(math::Min(VoxelFloorDiv(max.x, size), origin.x + pages - 1),
                             math::Min(VoxelFloorDiv(max.y, size), origin.y + pages - 1),
                             math::Min(VoxelFloorDiv(max.z, size), origin.z + pages - 1))};
}

template <typename Visit>
void EachPage(const PageRange& range, Visit&& visit) noexcept {
    for (int32 z = range.min.z; z <= range.max.z; ++z) {
        for (int32 y = range.min.y; y <= range.max.y; ++y) {
            for (int32 x = range.min.x; x <= range.max.x; ++x) {
                visit(IntVec3(x, y, z));
            }
        }
    }
}

} // namespace

// TakeUpdates 한 번의 진행 값이다.
struct VoxelClipmap::TakeState {
    const VoxelUpdateBudget& budget;
    VoxelPageMeasure measure;
    void* user;
    Array<VoxelPageUpdate>& out;
    uint32 probes = 0;
    uint64 cost = 0;
    // 비용이나 할당 때문에 이번 프레임을 끝낸다.
    bool stopped = false;
    bool outOfMemory = false;
    // brick을 빼앗을 가장 낮은 순위 페이지다(victimKnown이면 이미 찾았다 — 없으면 null).
    bool victimKnown = false;
    Page* victim = nullptr;
    uint32 victimLevel = 0;
    int32 victimDistance = 0;
};

VoxelClipmap::VoxelClipmap(Allocator& allocator) noexcept
    : pages_(allocator), rowNodes_(allocator), candidates_(allocator), origins_(allocator),
      freeBricks_(allocator) {
}

Result<void> VoxelClipmap::Configure(const VoxelConeTracingSettings& settings) noexcept {
    if (ValidateVoxelConeTracingSettings(settings) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize perLevel =
        static_cast<usize>(settings.pagesPerAxis) * settings.pagesPerAxis * settings.pagesPerAxis;
    const uint32 capacity = VoxelBrickCapacity(settings);
    if (!pages_.TryResize(perLevel * settings.levels * VoxelLayerCount) ||
        !origins_.TryResize(settings.levels) || !freeBricks_.TryResize(capacity)) {
        configured_ = false;
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (Page& page : pages_) {
        page = Page{};
    }

    for (IntVec3& origin : origins_) {
        origin = IntVec3(0, 0, 0);
    }

    // 뒤에서 꺼내므로 낮은 번호가 먼저 나간다.
    for (uint32 index = 0; index < capacity; ++index) {
        freeBricks_[index] = capacity - 1 - index;
    }

    rowNodes_.Clear();
    settings_ = settings;
    configured_ = true;
    changedLevels_ = 0;
    brickOverflow_ = 0;
    frame_ = 0;
    return Result<void>::Success();
}

usize VoxelClipmap::SlotOf(uint32 level, const IntVec3& page) const noexcept {
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    const usize x = static_cast<usize>(VoxelWrap(page.x, n));
    const usize y = static_cast<usize>(VoxelWrap(page.y, n));
    const usize z = static_cast<usize>(VoxelWrap(page.z, n));
    const usize p = settings_.pagesPerAxis;
    return static_cast<usize>(level) * p * p * p + (z * p + y) * p + x;
}

bool VoxelClipmap::InWindow(uint32 level, const IntVec3& page) const noexcept {
    const IntVec3& origin = origins_[level];
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    return page.x >= origin.x && page.x < origin.x + n && page.y >= origin.y &&
           page.y < origin.y + n && page.z >= origin.z && page.z < origin.z + n;
}

const VoxelClipmap::Page* VoxelClipmap::Find(VoxelLayer layer, uint32 level,
                                             const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return nullptr;
    }

    const Page& entry =
        pages_[static_cast<usize>(layer) * PageTableTexelCount() + SlotOf(level, page)];
    return entry.live && entry.page == page ? &entry : nullptr;
}

uint32 VoxelClipmap::LevelOf(usize index) const noexcept {
    const usize total = PageTableTexelCount();
    return static_cast<uint32>(index % total / (total / settings_.levels));
}

int32 VoxelClipmap::DistanceOf(usize index) const noexcept {
    return VoxelChebyshev(pages_[index].page, VoxelPageOf(settings_, LevelOf(index), camera_));
}

uint32 VoxelClipmap::TableValue(const Page& page) noexcept {
    return page.occupied && !page.built ? VoxelUnbuiltBrick : page.brick;
}

void VoxelClipmap::MarkPage(Page& page) noexcept {
    if (page.live && page.occupied && !page.dirty) {
        page.dirty = true;
        page.dirtySince = frame_;
    }
}

void VoxelClipmap::ReleaseBrick(Page& page, uint32 level) noexcept {
    if (page.brick != VoxelNoBrick) {
        // 처음 크기까지만 돌아오므로 다시 할당하지 않는다.
        (void)freeBricks_.TryPushBack(page.brick);
        page.brick = VoxelNoBrick;
        changedLevels_ |= 1u << level;
    }
}

void VoxelClipmap::ReturnUnusedBrick(Page& page) noexcept {
    if (page.brick != VoxelNoBrick) {
        (void)freeBricks_.TryPushBack(page.brick);
        page.brick = VoxelNoBrick;
    }
}

Result<void> VoxelClipmap::Update(const Vec3d& camera, Span<const VoxelOccupant> occupants,
                                  Span<const uint8> windowPages, Span<const uint32> staticCounts,
                                  Span<const uint32> movableCounts) noexcept {
    changedLevels_ = 0;
    if (!configured_) {
        return Result<void>::Success();
    }

    ++frame_;
    camera_ = camera;
    rowNodes_.Clear();
    for (Page& page : pages_) {
        page.firstRow = NoRow;
        page.windowPage = false;
        page.groupPage = false;
    }

    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    const usize total = PageTableTexelCount();
    const bool hasWindowPages = windowPages.Size() == total;
    const Span<const uint32> groupCounts[VoxelLayerCount] = {staticCounts, movableCounts};
    usize windowPage = 0;
    usize groupPages[VoxelLayerCount] = {};
    bool outOfMemory = false;
    for (uint32 level = 0; level < settings_.levels; ++level) {
        const IntVec3 nextOrigin = VoxelWindowOriginAt(settings_, level, camera);
        if (origins_[level] != nextOrigin) {
            changedLevels_ |= 1u << level;
            origins_[level] = nextOrigin;
        }

        const double size = VoxelPageSizeOfLevel(settings_, level);
        const IntVec3 origin = origins_[level];
        // 앞에 끼워 넣으므로 뒤에서부터 넣어 행 오름차순으로 만든다.
        for (usize next = occupants.Size(); next > 0; --next) {
            const VoxelOccupant& occupant = occupants[next - 1];
            const usize base = static_cast<usize>(occupant.layer) * total;
            EachPage(RangeOf(occupant.bounds.min, occupant.bounds.max, size, origin, n),
                     [&](const IntVec3& page) noexcept {
                         Page& entry = pages_[base + SlotOf(level, page)];
                         const uint32 node = static_cast<uint32>(rowNodes_.Size());
                         if (!rowNodes_.TryPushBack(RowNode{occupant.row, entry.firstRow})) {
                             outOfMemory = true;
                             return;
                         }

                         entry.firstRow = node;
                     });
        }

        const PageRange window{origin,
                               IntVec3(origin.x + n - 1, origin.y + n - 1, origin.z + n - 1)};
        if (hasWindowPages) {
            const usize base = static_cast<usize>(VoxelLayer::Static) * total;
            EachPage(window, [&](const IntVec3& world) noexcept {
                pages_[base + SlotOf(level, world)].windowPage = windowPages[windowPage++] != 0;
            });
        }

        for (uint32 layer = 0; layer < VoxelLayerCount; ++layer) {
            const bool hasGroups = groupCounts[layer].Size() == total;
            EachPage(window, [&](const IntVec3& world) noexcept {
                Page& page = pages_[layer * total + SlotOf(level, world)];
                page.groupPage = hasGroups && groupCounts[layer][groupPages[layer]++] != 0;
                const bool occupied = page.firstRow != NoRow || page.windowPage || page.groupPage;
                if (page.live && page.page == world && page.occupied == occupied) {
                    return;
                }

                // 창을 떠났거나 점유가 바뀐 칸이다. 새 페이지는 아직 만들지 않았다.
                const bool stays = page.live && page.page == world;
                const uint32 before = TableValue(page);
                ReleaseBrick(page, level);
                const uint32 firstRow = page.firstRow;
                const bool inWindowPages = page.windowPage;
                const bool inGroupPages = page.groupPage;
                page = Page{};
                page.page = world;
                page.firstRow = firstRow;
                page.windowPage = inWindowPages;
                page.groupPage = inGroupPages;
                page.live = true;
                page.occupied = occupied;
                MarkPage(page);
                // 창이 움직여 바뀐 칸은 위에서 단계를 적었다.
                if (stays && TableValue(page) != before) {
                    changedLevels_ |= 1u << level;
                }
            });
        }
    }

    return outOfMemory ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

void VoxelClipmap::MarkDirty(VoxelLayer layer, uint32 level, const Vec3d& min,
                             const Vec3d& max) noexcept {
    if (!configured_ || level >= settings_.levels) {
        return;
    }

    const usize base = static_cast<usize>(layer) * PageTableTexelCount();
    EachPage(RangeOf(min, max, VoxelPageSizeOfLevel(settings_, level), origins_[level],
                     static_cast<int32>(settings_.pagesPerAxis)),
             [&](const IntVec3& page) noexcept { MarkPage(pages_[base + SlotOf(level, page)]); });
}

void VoxelClipmap::MarkPages(VoxelLayer layer, Span<const uint8> marks) noexcept {
    const usize total = PageTableTexelCount();
    if (!configured_ || marks.Size() != total) {
        return;
    }

    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    const usize base = static_cast<usize>(layer) * total;
    usize next = 0;
    for (uint32 level = 0; level < settings_.levels; ++level) {
        const IntVec3 origin = origins_[level];
        const PageRange window{origin,
                               IntVec3(origin.x + n - 1, origin.y + n - 1, origin.z + n - 1)};
        EachPage(window, [&](const IntVec3& page) noexcept {
            if (marks[next++] != 0) {
                MarkPage(pages_[base + SlotOf(level, page)]);
            }
        });
    }
}

uint32 VoxelClipmap::PageCount(const VoxelBounds& bounds) const noexcept {
    uint32 count = 0;
    for (uint32 level = 0; configured_ && level < settings_.levels; ++level) {
        EachPage(RangeOf(bounds.min, bounds.max, VoxelPageSizeOfLevel(settings_, level),
                         origins_[level], static_cast<int32>(settings_.pagesPerAxis)),
                 [&count](const IntVec3&) noexcept { ++count; });
    }

    return count;
}

void VoxelClipmap::MarkPageDirty(const VoxelPageUpdate& page) noexcept {
    if (Find(page.layer, page.level, page.page) != nullptr) {
        MarkPage(pages_[static_cast<usize>(page.layer) * PageTableTexelCount() +
                        SlotOf(page.level, page.page)]);
    }
}

Result<void> VoxelClipmap::CollectCandidates() noexcept {
    candidates_.Clear();
    for (usize index = 0; index < pages_.Size(); ++index) {
        const Page& page = pages_[index];
        if (!page.dirty) {
            continue;
        }

        Candidate candidate;
        candidate.index = index;
        candidate.level = LevelOf(index);
        candidate.distance = DistanceOf(index);
        candidate.built = page.built;
        candidate.rank = static_cast<double>(frame_ - page.dirtySince + 1) *
                         static_cast<double>(1u << (settings_.levels - candidate.level)) /
                         (1.0 + candidate.distance);
        if (auto pushed = candidates_.TryPushBack(candidate); !pushed) {
            return pushed;
        }
    }

    // 아직 만들지 않은 페이지 묶음이 앞, 만든 페이지 묶음이 뒤다.
    candidates_.Sort([this](const Candidate& left, const Candidate& right) noexcept {
        if (left.built != right.built) {
            return !left.built;
        }

        if (left.built && left.rank != right.rank) {
            return left.rank > right.rank;
        }

        if (left.level != right.level) {
            return left.built ? left.level < right.level : left.level > right.level;
        }

        if (left.distance != right.distance) {
            return left.distance < right.distance;
        }

        const IntVec3& a = pages_[left.index].page;
        const IntVec3& b = pages_[right.index].page;
        if (a.z != b.z) {
            return a.z < b.z;
        }

        if (a.y != b.y) {
            return a.y < b.y;
        }

        return a.x != b.x ? a.x < b.x : left.index < right.index;
    });
    return Result<void>::Success();
}

void VoxelClipmap::FindVictim(TakeState& state) noexcept {
    state.victimKnown = true;
    state.victim = nullptr;
    for (usize index = 0; index < pages_.Size(); ++index) {
        Page& page = pages_[index];
        if (page.brick == VoxelNoBrick || page.takenFrame == frame_) {
            continue;
        }

        const uint32 level = LevelOf(index);
        const int32 distance = DistanceOf(index);
        if (state.victim == nullptr || level < state.victimLevel ||
            (level == state.victimLevel && distance > state.victimDistance)) {
            state.victim = &page;
            state.victimLevel = level;
            state.victimDistance = distance;
        }
    }
}

bool VoxelClipmap::AcquireBrick(const Candidate& candidate, Page& page, TakeState& state) noexcept {
    if (freeBricks_.IsEmpty()) {
        if (!state.victimKnown) {
            FindVictim(state);
        }

        if (state.victim == nullptr || state.victimLevel > candidate.level ||
            (state.victimLevel == candidate.level && state.victimDistance <= candidate.distance)) {
            return false;
        }

        // 빼앗긴 페이지는 다시 "아직 만들지 않음"이 된다(표면이 있다는 것은 안다).
        Page& victim = *state.victim;
        ReleaseBrick(victim, state.victimLevel);
        victim.built = false;
        victim.dirty = false;
        MarkPage(victim);
        state.victimKnown = false;
    }

    page.brick = freeBricks_.TryPopBack().Value();
    return true;
}

bool VoxelClipmap::TakePage(const Candidate& candidate, TakeState& state) noexcept {
    Page& page = pages_[candidate.index];
    VoxelPageUpdate update{candidate.level, page.page, VoxelNoBrick,
                           static_cast<VoxelLayer>(candidate.index / PageTableTexelCount())};
    // 표면이 있다고 이미 아는 페이지는 brick을 얻을 수 있을 때만 다시 잰다.
    const bool hadBrick = page.brick != VoxelNoBrick;
    if (!hadBrick && page.hasSurface && !AcquireBrick(candidate, page, state)) {
        ++brickOverflow_;
        return false;
    }

    ++state.probes;
    const uint64 cost = state.measure != nullptr ? state.measure(state.user, update) : 1u;
    if (cost == 0) {
        const uint32 before = TableValue(page);
        if (hadBrick) {
            ReleaseBrick(page, candidate.level);
        } else {
            ReturnUnusedBrick(page);
        }

        page.built = true;
        page.dirty = false;
        page.hasSurface = false;
        // "아직 만들지 않음"에서 "비어 있음"이 돼도 광선이 읽는 값이 바뀐다(36.7.3절).
        if (!hadBrick && TableValue(page) != before) {
            changedLevels_ |= 1u << candidate.level;
        }

        return false;
    }

    page.hasSurface = true;
    const bool overCost = !state.out.IsEmpty() && state.cost + cost > state.budget.cost;
    const bool haveBrick =
        !overCost && (page.brick != VoxelNoBrick || AcquireBrick(candidate, page, state));
    if (overCost || !haveBrick) {
        // 이번에 얻은 brick은 내용이 없으므로 돌려준다.
        if (!hadBrick) {
            ReturnUnusedBrick(page);
        }

        state.stopped = overCost;
        brickOverflow_ += haveBrick || overCost ? 0u : 1u;
        return false;
    }

    update.brick = page.brick;
    if (!state.out.TryPushBack(update)) {
        if (!hadBrick) {
            ReturnUnusedBrick(page);
        }

        state.stopped = true;
        state.outOfMemory = true;
        return false;
    }

    state.cost += cost;
    page.built = true;
    page.dirty = false;
    page.takenFrame = frame_;
    return true;
}

Result<void> VoxelClipmap::TakeUpdates(const VoxelUpdateBudget& budget, VoxelPageMeasure measure,
                                       void* user, Array<VoxelPageUpdate>& out) noexcept {
    out.Clear();
    if (!configured_ || budget.pages == 0) {
        return Result<void>::Success();
    }

    if (auto collected = CollectCandidates(); !collected) {
        return collected;
    }

    usize unbuilt = 0;
    while (unbuilt < candidates_.Size() && !candidates_[unbuilt].built) {
        ++unbuilt;
    }

    TakeState state{budget, measure, user, out};
    const auto take = [&](usize& next, usize end, uint32 pages, uint32 probes) noexcept {
        while (next < end && !state.stopped && out.Size() < pages && state.probes < probes) {
            (void)TakePage(candidates_[next++], state);
        }
    };
    usize nextUnbuilt = 0;
    usize nextBuilt = unbuilt;
    take(nextUnbuilt, unbuilt, (budget.pages + UnbuiltShareDivisor - 1) / UnbuiltShareDivisor,
         (budget.probes + UnbuiltShareDivisor - 1) / UnbuiltShareDivisor);
    take(nextBuilt, candidates_.Size(), budget.pages, budget.probes);
    take(nextUnbuilt, unbuilt, budget.pages, budget.probes);
    return state.outOfMemory ? Result<void>::Failure(ErrorCode::OutOfMemory)
                             : Result<void>::Success();
}

bool VoxelClipmap::InWindowPages(const VoxelPageUpdate& page) const noexcept {
    const Page* entry = Find(page.layer, page.level, page.page);
    return entry != nullptr && entry->windowPage;
}

bool VoxelClipmap::InGroupPages(const VoxelPageUpdate& page) const noexcept {
    const Page* entry = Find(page.layer, page.level, page.page);
    return entry != nullptr && entry->groupPage;
}

IntVec3 VoxelClipmap::WindowOrigin(uint32 level) const noexcept {
    return level < origins_.Size() ? origins_[level] : IntVec3(0, 0, 0);
}

uint32 VoxelClipmap::BrickOf(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept {
    const Page* entry = Find(layer, level, page);
    return entry != nullptr ? entry->brick : VoxelNoBrick;
}

bool VoxelClipmap::IsOccupied(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept {
    const Page* entry = Find(layer, level, page);
    return entry != nullptr && entry->occupied;
}

bool VoxelClipmap::IsBuilt(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept {
    const Page* entry = Find(layer, level, page);
    return entry != nullptr && entry->built;
}

bool VoxelClipmap::IsDirty(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept {
    const Page* entry = Find(layer, level, page);
    return entry != nullptr && entry->dirty;
}

uint32 VoxelClipmap::FreeBrickCount() const noexcept {
    return static_cast<uint32>(freeBricks_.Size());
}

usize VoxelClipmap::PageTableTexelCount() const noexcept {
    return configured_ ? pages_.Size() / VoxelLayerCount : 0;
}

bool VoxelClipmap::FillPageTable(Span<uint32> out) const noexcept {
    const usize total = PageTableTexelCount();
    if (!configured_ || out.Size() != total) {
        return false;
    }

    for (usize slot = 0; slot < total; ++slot) {
        out[slot] = VoxelPageTableEntry(TableValue(pages_[slot]), TableValue(pages_[total + slot]));
    }

    return true;
}

} // namespace rocks::render
