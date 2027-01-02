#include <Renderer/VirtualShadowPageReference.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowPageLayout.h>

#include "VirtualShadowPageCells.h"

namespace rocks::render {

namespace virtual_shadow_page_reference {

namespace layout = virtual_shadow_layout;

using namespace virtual_shadow_cells;
using Page = VirtualShadowPageReference::Page;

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

double LargestOf(const Vec3d& value) noexcept {
    return math::Max(math::Max(math::Abs(value.x), math::Abs(value.y)), math::Abs(value.z));
}

// 받는 곳 mask에서 칸 하나의 자리다.
struct MaskBit {
    uint32 word = 0;
    uint32 bits = 0;
};

// x, y는 맵 전체에서 센 칸(16 texel)이다.
MaskBit MaskBitOf(const VirtualShadowMap& map, uint32 x, uint32 y) noexcept {
    constexpr uint32 Cells = layout::VirtualShadowMaskCells;
    const uint32 page = y / Cells * SideOf(0) + x / Cells;
    const uint32 bit = y % Cells * Cells + x % Cells;
    return {map.mask + page * layout::VirtualShadowMaskWords + bit / 32, 1u << (bit % 32)};
}

// 투영한 상자다. 자리는 맵 전체를 1로 본 것이고 y는 아래로 는다.
struct Projected {
    bool visible = false;
    double low[2] = {0.0, 0.0};
    double high[2] = {1.0, 1.0};
};

// slack은 mip 0의 texel이다.
Projected ProjectBox(const VirtualShadowProjection& projection, const Vec3d& center,
                     const Vec3d& extent, double slack) noexcept {
    // 깊이와 w에서 이 비율의 차이는 어느 쪽이든 맞다.
    constexpr double DepthSlack = 1.0e-5;
    const Mat4d toClip = VirtualShadowOriginToClip(projection);
    const double edge = slack * 2.0 / layout::VirtualShadowMapTexels;
    double minW = NumericLimits<double>::Max();
    double maxW = -NumericLimits<double>::Max();
    double maxZ = -NumericLimits<double>::Max();
    double low[2] = {minW, minW};
    double high[2] = {maxW, maxW};
    bool outside[4] = {true, true, true, true};
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d point = center - projection.origin +
                            Vec3d((corner & 1) != 0 ? extent.x : -extent.x,
                                  (corner & 2) != 0 ? extent.y : -extent.y,
                                  (corner & 4) != 0 ? extent.z : -extent.z);
        const Vec4d clip = toClip.TransformVector4(Vec4d(point.x, point.y, point.z, 1.0));
        const double limit = clip.w + edge * math::Abs(clip.w);
        outside[0] = outside[0] && clip.x > limit;
        outside[1] = outside[1] && -clip.x > limit;
        outside[2] = outside[2] && clip.y > limit;
        outside[3] = outside[3] && -clip.y > limit;
        minW = math::Min(minW, clip.w);
        maxW = math::Max(maxW, clip.w);
        maxZ = math::Max(maxZ, clip.z);
        if (clip.w > 0.0) {
            const double place[2] = {clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5};
            for (uint32 axis = 0; axis < 2; ++axis) {
                low[axis] = math::Min(low[axis], place[axis]);
                high[axis] = math::Max(high[axis], place[axis]);
            }
        }
    }

    Projected result;
    const double depthSlack = slack * DepthSlack;
    const bool between = projection.orthographic
                             ? maxZ > -depthSlack
                             : maxW > projection.nearZ - depthSlack * math::Max(1.0, maxW);
    result.visible = between && !(outside[0] || outside[1] || outside[2] || outside[3]);
    // 광원의 앞뒤에 걸친 상자는 맵 전체를 덮는 것으로 본다.
    if (projection.orthographic || minW > depthSlack * math::Max(1.0, maxW)) {
        for (uint32 axis = 0; axis < 2; ++axis) {
            result.low[axis] = math::Clamp(low[axis] - edge * 0.5, 0.0, 1.0);
            result.high[axis] = math::Clamp(high[axis] + edge * 0.5, 0.0, 1.0);
        }
    }

    return result;
}

} // namespace virtual_shadow_page_reference

VirtualShadowInvalidatedPages
VirtualShadowInvalidatedPagesOf(const VirtualShadowMap& map, uint32 mip,
                                const VirtualShadowInvalidation& invalidation, const Vec3d& camera,
                                double slack) noexcept {
    using namespace virtual_shadow_page_reference;
    const uint32 lastPage = SideOf(mip) - 1;
    VirtualShadowInvalidatedPages pages;
    if (invalidation.wholeMaps) {
        return {true, 0, 0, lastPage, lastPage};
    }

    const Vec3d extent(static_cast<double>(invalidation.extent.x),
                       static_cast<double>(invalidation.extent.y),
                       static_cast<double>(invalidation.extent.z));
    const double size = LargestOf(invalidation.center - camera) +
                        LargestOf(map.projection.origin - camera) + LargestOf(extent);
    const Projected box = ProjectBox(map.projection, invalidation.center,
                                     extent + Vec3d::Splat(size / 2097152.0), slack);
    if (!box.visible) {
        return pages;
    }

    // 가운데를 덮는 texel에서 하나씩 넓힌다.
    const double texels = static_cast<double>(layout::VirtualShadowMapTexels >> mip);
    const auto pageOf = [&](double texel) noexcept {
        const int64 whole = math::FloorToInt64(math::Clamp(texel, 0.0, texels - 1.0));
        return static_cast<uint32>(whole >> layout::VirtualShadowPageShift);
    };
    pages.any = true;
    pages.firstX = pageOf(math::Max(box.low[0] * texels + 0.5, 0.0) - 1.0);
    pages.firstY = pageOf(math::Max(box.low[1] * texels + 0.5, 0.0) - 1.0);
    pages.lastX = pageOf(math::Max(box.high[0] * texels - 0.5, 0.0) + 1.0);
    pages.lastY = pageOf(math::Max(box.high[1] * texels - 0.5, 0.0) + 1.0);
    return pages;
}

VirtualShadowPageReference::VirtualShadowPageReference(Allocator& allocator,
                                                       uint32 pageCount) noexcept
    : pageCount_(pageCount), redraw_(pageCount), pages_(allocator), order_(allocator),
      table_(allocator), flags_(allocator), requests_(allocator), init_(allocator) {
}

Result<void> VirtualShadowPageReference::Run(const VirtualShadowPageRun& run) noexcept {
    const VirtualShadowMapList& maps = *run.maps;
    const usize cells = maps.Blocks().Size() * virtual_shadow_layout::VirtualShadowBlockCells;
    if (run.numbers.run == run.numbers.frameFirst) {
        table_.Clear();
        if (auto sized = table_.TryResize(cells); !sized) {
            return sized;
        }

        redraw_.Plan(run.frame, !started_);
    }

    requests_.Clear();
    flags_.Clear();
    init_.Clear();
    refinedLayers_ = 0;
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
    if (started_ && run.numbers.run == run.numbers.frameFirst) {
        Invalidate(run);
    }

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
                if (!mark.detail && CullsByVirtualShadowMask(map)) {
                    // 거친 페이지는 어디를 읽을지 모른다.
                    const uint32 words =
                        map.mask + (y * SideOf(0) + x) * layout::VirtualShadowMaskWords;
                    flags_[words] = NumericLimits<uint32>::Max();
                    flags_[words + 1] = NumericLimits<uint32>::Max();
                }
            }
        }
    }

    for (const VirtualShadowCellMark& mark : run.cells) {
        const VirtualShadowMap& map = maps[mark.map];
        if (!CullsByVirtualShadowMask(map)) {
            continue;
        }

        for (uint32 y = mark.firstY; y <= mark.lastY; ++y) {
            for (uint32 x = mark.firstX; x <= mark.lastX; ++x) {
                const MaskBit bit = MaskBitOf(map, x, y);
                flags_[bit.word] |= bit.bits;
            }
        }
    }

    return Result<void>::Success();
}

void VirtualShadowPageReference::Invalidate(const VirtualShadowPageRun& run) noexcept {
    using namespace virtual_shadow_page_reference;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    for (const VirtualShadowInvalidation& entry : run.invalidations) {
        const uint32 bits = layout::VirtualShadowPageInvalidDynamic |
                            (entry.touchesStatic ? layout::VirtualShadowPageInvalidStatic : 0u);
        for (uint32 bit = 0; bit < 32; ++bit) {
            if (((entry.maps >> bit) & 1u) == 0) {
                continue;
            }

            const VirtualShadowMap& map = maps[entry.firstMap + bit];
            for (uint32 mip = map.firstMip; mip <= LastMipOf(map); ++mip) {
                const VirtualShadowInvalidatedPages pages =
                    VirtualShadowInvalidatedPagesOf(map, mip, entry, run.camera);
                if (!pages.any) {
                    continue;
                }

                // 사각형이 8 × 8칸 안에 드는 가장 또렷한 단에 적는다.
                uint32 step = 0;
                while ((pages.lastX >> step) - (pages.firstX >> step) >=
                           layout::VirtualShadowInvalidationCells ||
                       (pages.lastY >> step) - (pages.firstY >> step) >=
                           layout::VirtualShadowInvalidationCells) {
                    ++step;
                }

                for (uint32 y = pages.firstY >> step; y <= pages.lastY >> step; ++y) {
                    for (uint32 x = pages.firstX >> step; x <= pages.lastX >> step; ++x) {
                        flags_[FlagCellOf(map, mip, mip + step, x << step, y << step)] |= bits;
                    }
                }
            }
        }
    }
}

Result<void> VirtualShadowPageReference::UpdatePages(const VirtualShadowPageRun& run) noexcept {
    using namespace virtual_shadow_page_reference;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    const bool first = run.numbers.run == run.numbers.frameFirst;
    const VirtualShadowPageWindow lodWindow =
        run.invalidateOnLodDelta ? VirtualShadowLodWindowOf(pageCount_, run.maps->Serial())
                                 : VirtualShadowPageWindow{};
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

        if (first && run.resetHzb) {
            page.hzbReady = false;
            page.hzbPrevious = false;
            page.hzbChanged = false;
        }

        if (page.used && first && run.redrawAll) {
            page.staticValid = false;
            page.dynamicValid = false;
        }

        uint32 group = layout::VirtualShadowGroupEmpty;
        if (page.used) {
            const VirtualShadowMap& map = maps[page.map];
            const uint32 cell = CellOf(map, page.mip, page.x, page.y);
            const Request& request = requests_[cell];
            uint32 invalid = 0;
            for (uint32 level = page.mip; level < layout::VirtualShadowMipCount; ++level) {
                invalid |= flags_[FlagCellOf(map, page.mip, level, page.x, page.y)];
            }

            page.staticValid =
                page.staticValid && (invalid & layout::VirtualShadowPageInvalidStatic) == 0;
            // 변화를 미루는 맵은 낡음을 보지 않는다. 다시 그려야 하면 바로 버린다.
            const auto markStale = [&]() noexcept {
                (map.frozen ? page.dynamicValid : page.dynamicStale) = !map.frozen;
            };
            if ((invalid & layout::VirtualShadowPageInvalidDynamic) != 0) {
                markStale();
            }

            // 목록이 넘친 프레임에 그린 층에는 빠진 물체가 있을 수 있다.
            if (first) {
                page.staticValid = page.staticValid && !redraw_.Redraws(number, page.staticDrawn);
                page.dynamicValid = page.dynamicValid && !redraw_.Redraws(number, page.drawn);
                // 성기게 그린 층은 새 page가 올라왔거나 오래됐으면 다시 그린다.
                const auto refines = [&](uint32 lodPage, uint32 drawn) noexcept {
                    return number >= lodWindow.first &&
                           number < lodWindow.first + lodWindow.count &&
                           (lodPage != run.polyteRevision ||
                            run.frame - drawn >= layout::VirtualShadowLodRetryFrames);
                };
                if (page.staticLodPending && refines(page.staticLodPage, page.staticDrawn)) {
                    page.staticValid = false;
                    ++refinedLayers_;
                }

                if (page.dynamicLodPending && refines(page.dynamicLodPage, page.drawn)) {
                    markStale();
                    ++refinedLayers_;
                }
            }

            // 낡은 동적 층은 화소가 읽을 때만 다시 그린다. 거친 페이지는 낡은 채로 쓴다. 화면들이
            // 함께 쓰는 페이지는 프레임에 한 번만 그린다.
            const bool redrawsStale =
                (request.detail || !page.staticValid) && page.drawn != run.frame;
            if (map.frozen) {
                const bool valid = page.staticValid && page.dynamicValid;
                page.staticValid = valid;
                page.dynamicValid = valid;
            } else if (page.dynamicStale && redrawsStale) {
                page.dynamicStale = false;
                page.dynamicValid = false;
            }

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
                            MoveMask(run, number, x, y, steps);
                            break;
                        }
                    }
                }
            }
        }
    }
}

// 맵 number의 페이지 (x, y)를 읽으려던 광선은 steps단계 성긴 맵에서 시작한다. 그 광선이 닿을 수
// 있는 칸을 그 맵부터, 빠짐없이 있는 맵이 나올 때까지 켠다.
void VirtualShadowPageReference::MoveMask(const VirtualShadowPageRun& run, uint32 number, uint32 x,
                                          uint32 y, uint32 steps) noexcept {
    using namespace virtual_shadow_page_reference;
    constexpr int32 Cells = layout::VirtualShadowMaskCells;
    constexpr int32 Texels = layout::VirtualShadowMaskCellTexels;
    const Span<const VirtualShadowMap> maps = run.maps->Maps();
    const VirtualShadowMap& from = maps[number];
    if (!CullsByVirtualShadowMask(from)) {
        return;
    }

    const uint32 words = from.mask + (y * SideOf(0) + x) * layout::VirtualShadowMaskWords;
    if (flags_[words] == 0 && flags_[words + 1] == 0) {
        return;
    }

    // GPU가 읽는 단정밀도의 값이다.
    const VirtualShadowMaskReach reach = VirtualShadowMaskReachOf(
        from.sourceSine, VirtualShadowTexelSize(from.projection, 1.0), run.screen);
    const int32 wide = math::CeilToInt32(static_cast<double>(static_cast<float>(reach.thick)));
    const int32 page[2] = {static_cast<int32>(x), static_cast<int32>(y)};
    int32 low[2] = {};
    int32 high[2] = {};
    for (uint32 axis = 0; axis < 2; ++axis) {
        const int32 last = static_cast<int32>(layout::VirtualShadowMapTexels) - 1;
        const int32 first = page[axis] * Cells * Texels;
        low[axis] = math::Clamp(first - wide, 0, last) / Texels;
        high[axis] = math::Clamp(first + Cells * Texels - 1 + wide, 0, last) / Texels;
    }

    bool complete = false;
    for (uint32 step = 1; step <= from.stepsLeft && !complete; ++step) {
        const VirtualShadowMap& before = maps[number + step - 1];
        const int32 offset[2] = {before.nextOffset.x * Cells, before.nextOffset.y * Cells};
        for (uint32 axis = 0; axis < 2; ++axis) {
            low[axis] = low[axis] / 2 + offset[axis];
            high[axis] = high[axis] / 2 + offset[axis];
        }

        if (step < steps) {
            continue;
        }

        // 칸을 하나씩 켠다. 페이지가 없는 칸은 더 성긴 맵이 받는다.
        const VirtualShadowMap& to = maps[number + step];
        complete = true;
        for (int32 cellY = low[1]; cellY <= high[1]; ++cellY) {
            for (int32 cellX = low[0]; cellX <= high[0]; ++cellX) {
                const uint32 entry = table_[CellOf(to, 0, static_cast<uint32>(cellX / Cells),
                                                   static_cast<uint32>(cellY / Cells))];
                if ((entry & layout::VirtualShadowTableHere) == 0) {
                    complete = false;
                } else if (CullsByVirtualShadowMask(to)) {
                    const MaskBit bit =
                        MaskBitOf(to, static_cast<uint32>(cellX), static_cast<uint32>(cellY));
                    flags_[bit.word] |= bit.bits;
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

        const bool drawStatic = map.usesStaticLayer && !page.staticValid;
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

        if (CullsByVirtualShadowMask(map)) {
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

        // HZB의 원본을 지우면 지난 HZB는 짐작에만 쓴다. 성긴 Polyte가 그려져 있던 층의 것은 버린다.
        if (map.usesStaticLayer ? drawStatic : drawDynamic) {
            const bool lodPending =
                map.usesStaticLayer ? page.staticLodPending : page.dynamicLodPending;
            page.hzbPrevious = !lodPending && (page.hzbReady || page.hzbPrevious);
            page.hzbReady = false;
            page.hzbChanged = false;
        }

        const bool wasDetail = page.drawnDetail;
        if (drawStatic) {
            if (auto pushed = init_.TryPushBack({number, layout::VirtualShadowInitBoth}); !pushed) {
                return pushed;
            }

            page.staticClean = true;
            page.dynamicClean = true;
            page.staticValid = true;
        } else if (drawDynamic && (!map.usesStaticLayer || !page.dynamicClean)) {
            // 정적 층이 없으면 복사할 것이 없다. 비우고 모두 다시 그린다.
            const uint32 mode = map.usesStaticLayer ? layout::VirtualShadowInitCopyStatic
                                                    : layout::VirtualShadowInitDynamic;
            if (auto pushed = init_.TryPushBack({number, mode}); !pushed) {
                return pushed;
            }

            page.dynamicClean = true;
        }

        if (drawDynamic) {
            // 받는 곳 mask로 거른 페이지에는 이번 화면이 읽는 칸의 물체만 있다. 거친 페이지는 칸이
            // 모두 켜져 있다.
            page.dynamicValid = page.coarseRequest || !CullsByVirtualShadowMask(map);
            page.dynamicStale = false;
            page.staticLodPending = page.staticLodPending && !drawStatic;
            page.dynamicLodPending = false;
            page.drawnDetail =
                !page.coarseRequest && (drawStatic || !map.usesStaticLayer || wasDetail);
            page.drawn = run.frame;
            page.staticDrawn = drawStatic ? run.frame : page.staticDrawn;
        }

        entry |= drawStatic ? layout::VirtualShadowTableDrawStatic : 0u;
        entry |= drawDynamic ? layout::VirtualShadowTableDrawDynamic : 0u;
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowPageReference::BuildHzbPages(Span<const VirtualShadowMap> maps, bool last,
                                                       Array<HzbPage>& out) noexcept {
    for (uint32 number = 0; number < pages_.Size(); ++number) {
        Page& page = pages_[number];
        if (!page.used) {
            continue;
        }

        if (page.hzbChanged) {
            if (auto pushed = out.TryPushBack({number, maps[page.map].usesStaticLayer}); !pushed) {
                return pushed;
            }

            page.hzbReady = true;
            page.hzbPrevious = false;
            page.hzbChanged = false;
        } else if (last && !page.hzbReady) {
            page.hzbPrevious = false;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
