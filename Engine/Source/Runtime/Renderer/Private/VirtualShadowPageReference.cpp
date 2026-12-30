#include <Renderer/VirtualShadowPageReference.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

namespace virtual_shadow_page_reference {

namespace layout = virtual_shadow_layout;

using Page = VirtualShadowPageReference::Page;

uint32 SideOf(uint32 mip) noexcept {
    return layout::VirtualShadowMapPages >> mip;
}

uint32 CellOf(const VirtualShadowMap& map, uint32 mip, uint32 x, uint32 y) noexcept {
    return map.table + VirtualShadowMipOffset(map.firstMip, mip) + y * SideOf(mip) + x;
}

// 맵의 가장 성긴 mip이다. 방향광의 단계는 mip이 하나뿐이다.
uint32 LastMipOf(const VirtualShadowMap& map) noexcept {
    return map.clipmap ? 0 : layout::VirtualShadowMipCount - 1;
}

// mip의 플래그 피라미드에서 page를 덮는 level(mip 이상) 칸의 자리다.
uint32 FlagCellOf(const VirtualShadowMap& map, uint32 mip, uint32 level, uint32 x,
                  uint32 y) noexcept {
    uint32 base = map.pageFlags;
    for (uint32 before = map.firstMip; before < mip; ++before) {
        for (uint32 side = SideOf(before); side != 0; side /= 2) {
            base += side * side;
        }
    }

    for (uint32 before = mip; before < level; ++before) {
        base += SideOf(before) * SideOf(before);
    }

    const uint32 shift = level - mip;
    return base + (y >> shift) * SideOf(level) + (x >> shift);
}

// 다음으로 성긴 자리로 옮긴다. 더 없으면 거짓이다.
bool StepCoarser(Span<const VirtualShadowMap> maps, uint32& map, uint32& mip, uint32& x,
                 uint32& y) noexcept {
    const VirtualShadowMap& now = maps[map];
    if (now.clipmap ? now.stepsLeft == 0 : mip == LastMipOf(now)) {
        return false;
    }

    x /= 2;
    y /= 2;
    if (now.clipmap) {
        x = static_cast<uint32>(static_cast<int32>(x) + now.nextOffset.x);
        y = static_cast<uint32>(static_cast<int32>(y) + now.nextOffset.y);
        ++map;
    } else {
        ++mip;
    }

    return true;
}

} // namespace virtual_shadow_page_reference

VirtualShadowPageReference::VirtualShadowPageReference(Allocator& allocator,
                                                       uint32 pageCount) noexcept
    : pageCount_(pageCount), pages_(allocator), order_(allocator), table_(allocator),
      flags_(allocator), requests_(allocator), init_(allocator) {
}

Result<void> VirtualShadowPageReference::Run(const VirtualShadowPageRun& run) noexcept {
    const VirtualShadowMapList& maps = *run.maps;
    const usize cells = maps.Blocks().Size() * virtual_shadow_layout::VirtualShadowBlockCells;
    if (run.numbers.run == run.numbers.frameFirst) {
        table_.Clear();
        if (auto sized = table_.TryResize(cells); !sized) {
            return sized;
        }
    }

    requests_.Clear();
    flags_.Clear();
    init_.Clear();
    if (auto sized = requests_.TryResize(cells); !sized) {
        return sized;
    }

    if (auto sized = flags_.TryResize(maps.FlagWords()); !sized) {
        return sized;
    }

    if (!started_) {
        if (auto sized = pages_.TryResize(pageCount_); !sized) {
            return sized;
        }

        for (uint32 page = 0; page < pageCount_; ++page) {
            if (auto pushed = order_.TryPushBack(page); !pushed) {
                return pushed;
            }
        }
    }

    Result<void> done = Mark(run);
    if (done) {
        done = UpdatePages(run);
    }

    if (done) {
        done = Allocate(run);
    }

    if (done) {
        Link(run);
        done = Prepare(run);
    }

    started_ = true;
    return done;
}

Result<void> VirtualShadowPageReference::Mark(const VirtualShadowPageRun& run) noexcept {
    using namespace virtual_shadow_page_reference;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    for (const VirtualShadowPageMark& mark : run.marks) {
        const VirtualShadowMap& map = maps[mark.map];
        for (uint32 y = mark.firstY; y <= mark.lastY; ++y) {
            for (uint32 x = mark.firstX; x <= mark.lastX; ++x) {
                Request& request = requests_[CellOf(map, mark.mip, x, y)];
                request.requested = true;
                request.detail = request.detail || mark.detail;
                if (map.mask != layout::VirtualShadowNone) {
                    const uint32 place = map.mask + (y * SideOf(0) + x) * 2;
                    flags_[place] = NumericLimits<uint32>::Max();
                    flags_[place + 1] = NumericLimits<uint32>::Max();
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowPageReference::UpdatePages(const VirtualShadowPageRun& run) noexcept {
    using namespace virtual_shadow_page_reference;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    const bool first = run.numbers.run == run.numbers.frameFirst;
    Array<uint32> groups[layout::VirtualShadowGroupCount] = {Array<uint32>(order_.GetAllocator()),
                                                             Array<uint32>(order_.GetAllocator()),
                                                             Array<uint32>(order_.GetAllocator())};
    for (const uint32 number : order_) {
        Page& page = pages_[number];
        if (page.used && first) {
            const Span<const VirtualShadowMapRemap> remaps = run.maps->Remaps();
            const VirtualShadowMapRemap remap =
                page.map < remaps.Size()
                    ? remaps[page.map]
                    : VirtualShadowMapRemap{layout::VirtualShadowNone, IntVec2()};
            const int32 x = static_cast<int32>(page.x) + remap.shift.x;
            const int32 y = static_cast<int32>(page.y) + remap.shift.y;
            const int32 side = static_cast<int32>(SideOf(page.mip));
            if (remap.map == layout::VirtualShadowNone || x < 0 || y < 0 || x >= side ||
                y >= side || page.mip < maps[remap.map].firstMip) {
                page = Page{};
            } else {
                page.map = remap.map;
                page.x = static_cast<uint32>(x);
                page.y = static_cast<uint32>(y);
            }
        }

        if (page.used && page.requested < run.numbers.expired) {
            page = Page{};
        }

        uint32 group = layout::VirtualShadowGroupEmpty;
        if (page.used) {
            const VirtualShadowMap& map = maps[page.map];
            const uint32 cell = CellOf(map, page.mip, page.x, page.y);
            const Request& request = requests_[cell];
            group = layout::VirtualShadowGroupAvailable;
            if (request.requested) {
                if (request.detail && !page.drawnDetail) {
                    page.staticValid = false;
                    page.dynamicValid = false;
                }

                page.coarseRequest = !request.detail;
                page.requested = run.numbers.run;
                const uint32 row = VirtualShadowPoolRowPages(pageCount_);
                table_[cell] = layout::VirtualShadowTableHere | layout::VirtualShadowTableAny |
                               (number % row) | ((number / row) << 10);
                group = layout::VirtualShadowGroupUsed;
            } else if (page.requested >= run.numbers.frameFirst ||
                       (map.view != VirtualShadowAllViews && map.view > run.view &&
                        page.requested >= run.numbers.previousFrameFirst && page.coarseRequest)) {
                group = layout::VirtualShadowGroupUsed;
            }
        }

        if (auto pushed = groups[group].TryPushBack(number); !pushed) {
            return pushed;
        }
    }

    order_.Clear();
    for (const Array<uint32>& group : groups) {
        for (const uint32 number : group) {
            if (auto pushed = order_.TryPushBack(number); !pushed) {
                return pushed;
            }
        }
    }

    free_ = pageCount_ - static_cast<uint32>(groups[layout::VirtualShadowGroupUsed].Size());
    return Result<void>::Success();
}

Result<void> VirtualShadowPageReference::Allocate(const VirtualShadowPageRun& run) noexcept {
    using namespace virtual_shadow_page_reference;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    struct Wanted {
        uint32 map = 0;
        uint32 mip = 0;
        uint32 x = 0;
        uint32 y = 0;
    };

    // 급한 요청을 앞에, 그 안에서는 표의 뒤쪽 칸을 앞에 둔다.
    Array<Wanted> wanted(order_.GetAllocator());
    for (uint32 tier = 0; tier < 2; ++tier) {
        for (usize number = maps.Size(); number-- > 0;) {
            const VirtualShadowMap& map = maps[number];
            for (uint32 mip = LastMipOf(map) + 1; mip-- > map.firstMip;) {
                const uint32 side = SideOf(mip);
                for (uint32 cell = side * side; cell-- > 0;) {
                    const uint32 x = cell % side;
                    const uint32 y = cell / side;
                    const uint32 place = CellOf(map, mip, x, y);
                    const Request& request = requests_[place];
                    const bool urgent = !request.detail || mip == layout::VirtualShadowMipCount - 1;
                    if (!request.requested || urgent != (tier == 0) ||
                        (table_[place] & layout::VirtualShadowTableHere) != 0) {
                        continue;
                    }

                    if (auto pushed = wanted.TryPushBack({static_cast<uint32>(number), mip, x, y});
                        !pushed) {
                        return pushed;
                    }
                }
            }
        }
    }

    wanted_ = static_cast<uint32>(wanted.Size());
    const uint32 given = math::Min(wanted_, free_);
    failed_ = wanted_ - given;
    const uint32 row = VirtualShadowPoolRowPages(pageCount_);
    for (uint32 index = 0; index < given; ++index) {
        const Wanted& request = wanted[index];
        const uint32 number = order_[index];
        const uint32 cell = CellOf(maps[request.map], request.mip, request.x, request.y);
        Page page;
        page.used = true;
        page.map = request.map;
        page.mip = request.mip;
        page.x = request.x;
        page.y = request.y;
        page.requested = run.numbers.run;
        page.coarseRequest = !requests_[cell].detail;
        pages_[number] = page;
        table_[cell] = layout::VirtualShadowTableHere | layout::VirtualShadowTableAny |
                       (number % row) | ((number / row) << 10);
    }

    // 준 페이지는 가장 최근에 쓴 것이다.
    Array<uint32> next(order_.GetAllocator());
    for (uint32 index = 0; index < pageCount_; ++index) {
        if (auto pushed = next.TryPushBack(order_[(index + given) % pageCount_]); !pushed) {
            return pushed;
        }
    }

    order_ = Move(next);
    return Result<void>::Success();
}

void VirtualShadowPageReference::Link(const VirtualShadowPageRun& run) noexcept {
    using namespace virtual_shadow_page_reference;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    for (uint32 number = 0; number < maps.Size(); ++number) {
        const VirtualShadowMap& map = maps[number];
        for (uint32 mip = map.firstMip; mip <= LastMipOf(map); ++mip) {
            for (uint32 y = 0; y < SideOf(mip); ++y) {
                for (uint32 x = 0; x < SideOf(mip); ++x) {
                    uint32& entry = table_[CellOf(map, mip, x, y)];
                    if ((entry & layout::VirtualShadowTableHere) != 0) {
                        continue;
                    }

                    entry = 0;
                    uint32 coarseMap = number;
                    uint32 coarseMip = mip;
                    uint32 coarseX = x;
                    uint32 coarseY = y;
                    uint32 steps = 0;
                    while (StepCoarser(maps, coarseMap, coarseMip, coarseX, coarseY)) {
                        ++steps;
                        const uint32 found =
                            table_[CellOf(maps[coarseMap], coarseMip, coarseX, coarseY)];
                        if ((found & layout::VirtualShadowTableHere) != 0) {
                            entry = layout::VirtualShadowTableAny |
                                    (steps << layout::VirtualShadowTableStepShift) |
                                    (found & 0xFFFFF);
                            break;
                        }
                    }
                }
            }
        }
    }
}

Result<void> VirtualShadowPageReference::Prepare(const VirtualShadowPageRun& run) noexcept {
    using namespace virtual_shadow_page_reference;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    const auto raise = [this](uint32 place, uint32 value) noexcept {
        flags_[place] = math::Max(flags_[place], value);
    };
    for (uint32 number = 0; number < pageCount_; ++number) {
        Page& page = pages_[number];
        if (!page.used || page.requested < run.numbers.frameFirst) {
            continue;
        }

        const VirtualShadowMap& map = maps[page.map];
        uint32& entry = table_[CellOf(map, page.mip, page.x, page.y)];
        entry &= ~(layout::VirtualShadowTableDrawStatic | layout::VirtualShadowTableDrawDynamic);
        if (page.requested != run.numbers.run) {
            continue;
        }

        const bool drawStatic = !page.staticValid;
        const bool drawDynamic = drawStatic || !page.dynamicValid;
        uint32 bits = layout::VirtualShadowPageAllocated;
        bits |= page.coarseRequest ? 0u : layout::VirtualShadowPageDetail;
        bits |= drawStatic ? layout::VirtualShadowPageStaticUncached : 0u;
        bits |= drawDynamic ? layout::VirtualShadowPageDynamicUncached : 0u;
        for (uint32 level = page.mip; level < layout::VirtualShadowMipCount; ++level) {
            flags_[FlagCellOf(map, page.mip, level, page.x, page.y)] |= bits;
        }

        for (uint32 kind = 0; kind < layout::VirtualShadowRectKinds; ++kind) {
            if (kind == layout::VirtualShadowRectDraw && !drawDynamic) {
                continue;
            }

            const uint32 base = page.map * layout::VirtualShadowMapRectWords +
                                (page.mip * layout::VirtualShadowRectKinds + kind) * 4;
            raise(base, layout::VirtualShadowMapPages - page.x);
            raise(base + 1, layout::VirtualShadowMapPages - page.y);
            raise(base + 2, page.x + 1);
            raise(base + 3, page.y + 1);
        }

        if (map.mask != layout::VirtualShadowNone) {
            // 칸 하나씩: level마다 칸의 폭이 두 배다.
            const uint32 base = map.mask + (page.y * SideOf(0) + page.x) * 2;
            const uint64 cells = flags_[base] | (uint64{flags_[base + 1]} << 32);
            for (uint32 cell = 0; cell < 64; ++cell) {
                if (((cells >> cell) & 1) == 0) {
                    continue;
                }

                const uint32 x = page.x * 8 + cell % 8;
                const uint32 y = page.y * 8 + cell / 8;
                uint32 place = map.mask;
                for (uint32 level = 1; level < layout::VirtualShadowMipCount; ++level) {
                    place += SideOf(level - 1) * SideOf(level - 1) * 2;
                    const uint32 levelX = x >> level;
                    const uint32 levelY = y >> level;
                    const uint32 bit = (levelY % 8) * 8 + levelX % 8;
                    flags_[place + (levelY / 8 * SideOf(level) + levelX / 8) * 2 + bit / 32] |=
                        1u << (bit % 32);
                }
            }
        }

        const bool wasDetail = page.drawnDetail;
        if (drawStatic) {
            if (auto pushed = init_.TryPushBack({number, layout::VirtualShadowInitBoth}); !pushed) {
                return pushed;
            }

            page.staticClean = true;
            page.dynamicClean = true;
            page.staticValid = true;
        } else if (drawDynamic && !page.dynamicClean) {
            if (auto pushed = init_.TryPushBack({number, layout::VirtualShadowInitCopyStatic});
                !pushed) {
                return pushed;
            }

            page.dynamicClean = true;
        }

        if (drawDynamic) {
            page.dynamicValid = map.mask == layout::VirtualShadowNone;
            page.drawnDetail = !page.coarseRequest && (drawStatic || wasDetail);
            page.drawn = run.frame;
        }

        entry |= drawStatic ? layout::VirtualShadowTableDrawStatic : 0u;
        entry |= drawDynamic ? layout::VirtualShadowTableDrawDynamic : 0u;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
