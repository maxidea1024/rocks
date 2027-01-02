#include "VirtualShadowMaskPages.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::render::virtual_shadow_layout;

namespace virtual_shadow_mask_pages {

constexpr uint32 PoolTexels = VirtualShadowMaskPages::PoolRowPages * VirtualShadowPageTexels;
constexpr uint32 PoolPages =
    VirtualShadowMaskPages::PoolRowPages * VirtualShadowMaskPages::PoolRowPages;

// 풀의 페이지가 번갈아 갖는 상태다: 그리지 않음, 움직이는 물체를 그림, 두 층을 그림, 정적 층을
// 복사만 함.
constexpr uint32 DrawKinds = 4;
constexpr uint32 DrawBits[DrawKinds] = {
    0, VirtualShadowTableDrawDynamic, VirtualShadowTableDrawDynamic | VirtualShadowTableDrawStatic,
    VirtualShadowTableDrawDynamic};

bool UsesStaticLayer(usize map) noexcept {
    return map % 3 != 0;
}

uint32 SlotOf(uint32 cell) noexcept {
    return ((cell >> VirtualShadowTablePageYShift) & VirtualShadowTablePageMask) *
               VirtualShadowMaskPages::PoolRowPages +
           ((cell >> VirtualShadowTablePageXShift) & VirtualShadowTablePageMask);
}

} // namespace virtual_shadow_mask_pages

VirtualShadowMaskPages::VirtualShadowMaskPages(Allocator& allocator) noexcept
    : words_(allocator), depths_(allocator), records_(allocator) {
}

bool VirtualShadowMaskPages::Begin(const render::VirtualShadowMapList& maps,
                                   const VirtualShadowMaskWorld& world) noexcept {
    using namespace virtual_shadow_mask_pages;
    maps_ = &maps;
    world_ = &world;
    pageCount_ = 0;
    const usize tableWords = maps.Blocks().Size() * VirtualShadowBlockCells;
    words_.Clear();
    depths_.Clear();
    if (!words_.TryResize(tableWords + maps.Maps().Size() * VirtualShadowMapWords) ||
        !depths_.TryResize(usize{PoolTexels} * PoolTexels)) {
        return false;
    }

    const Span<uint32> words(words_.Data(), words_.Size());
    for (usize map = 0; map < maps.Maps().Size(); ++map) {
        render::EncodeVirtualShadowMap(
            maps.Maps()[map], world.Screen(),
            words.Slice(tableWords + map * VirtualShadowMapWords, VirtualShadowMapWords));
    }

    return true;
}

bool VirtualShadowMaskPages::IsInMap(uint32 mip, const IntVec2& page) noexcept {
    const int32 pages = static_cast<int32>(VirtualShadowMapPages >> mip);
    return page.x >= 0 && page.y >= 0 && page.x < pages && page.y < pages;
}

usize VirtualShadowMaskPages::CellOf(uint32 map, uint32 mip, const IntVec2& page) const noexcept {
    const render::VirtualShadowMap& desc = maps_->Maps()[map];
    // 방향광의 맵은 mip이 하나다.
    const uint32 start = desc.clipmap ? 0 : render::VirtualShadowMipOffset(desc.firstMip, mip);
    return usize{desc.table} + start +
           static_cast<uint32>(page.y) * (VirtualShadowMapPages >> mip) +
           static_cast<uint32>(page.x);
}

void VirtualShadowMaskPages::Add(uint32 map, uint32 mip, const IntVec2& page) noexcept {
    using namespace virtual_shadow_mask_pages;
    uint32& cell = words_[CellOf(map, mip, page)];
    if ((cell & VirtualShadowTableHere) != 0 || pageCount_ >= PoolPages) {
        return;
    }

    const uint32 slot = pageCount_++;
    cell = VirtualShadowTableAny | VirtualShadowTableHere |
           (slot % PoolRowPages) << VirtualShadowTablePageXShift |
           (slot / PoolRowPages) << VirtualShadowTablePageYShift;
    Fill(maps_->Maps()[map].projection, mip, page, slot);
}

void VirtualShadowMaskPages::Fill(const render::VirtualShadowProjection& projection, uint32 mip,
                                  const IntVec2& page, uint32 slot) noexcept {
    using namespace virtual_shadow_mask_pages;
    // 방향광의 면은 장면보다 한참 뒤에서 시작한다. 그 앞에 있는 표면도 모두 담는다.
    constexpr double Behind = -1.0e12;
    const double width = VirtualShadowMapTexels >> mip;
    for (uint32 y = 0; y < VirtualShadowPageTexels; ++y) {
        for (uint32 x = 0; x < VirtualShadowPageTexels; ++x) {
            const double texelX = page.x * static_cast<double>(VirtualShadowPageTexels) + x + 0.5;
            const double texelY = page.y * static_cast<double>(VirtualShadowPageTexels) + y + 0.5;
            const double u = (texelX * 2.0 / width - 1.0) / projection.scale;
            const double v = (1.0 - texelY * 2.0 / width) / projection.scale;
            const Vec3d aside = projection.axisX * u + projection.axisY * v;
            double depth = 0.0;
            if (projection.orthographic) {
                const VirtualShadowMaskWorld::Hit hit =
                    world_->Trace(projection.origin + aside, projection.axisZ, Behind);
                depth = hit.found ? math::Clamp(0.5 - hit.distance / (2.0 * projection.depthRange),
                                                0.0, 1.0)
                                  : 0.0;
            } else {
                // 거리는 맵의 축으로 잰 깊이다.
                const VirtualShadowMaskWorld::Hit hit =
                    world_->Trace(projection.origin, projection.axisZ + aside, projection.nearZ);
                depth = hit.found ? projection.nearZ / hit.distance : 0.0;
            }

            const uint32 poolX = slot % PoolRowPages * VirtualShadowPageTexels + x;
            const uint32 poolY = slot / PoolRowPages * VirtualShadowPageTexels + y;
            depths_[usize{poolY} * PoolTexels + poolX] =
                platform::BitCast<uint32>(static_cast<float>(depth));
        }
    }
}

void VirtualShadowMaskPages::LinkCell(uint32& cell, uint32 coarse) noexcept {
    if ((cell & VirtualShadowTableHere) != 0 || (coarse & VirtualShadowTableAny) == 0) {
        return;
    }

    const uint32 step = (coarse & VirtualShadowTableHere) != 0
                            ? 0
                            : (coarse >> VirtualShadowTableStepShift) & VirtualShadowTableStepMask;
    constexpr uint32 Place = VirtualShadowTablePageMask << VirtualShadowTablePageXShift |
                             VirtualShadowTablePageMask << VirtualShadowTablePageYShift;
    cell = VirtualShadowTableAny | (coarse & Place) | (step + 1) << VirtualShadowTableStepShift;
}

void VirtualShadowMaskPages::Link() noexcept {
    // 다음 단계의 칸이 먼저 이어져 있어야 한다.
    for (usize index = maps_->Maps().Size(); index-- > 0;) {
        const uint32 map = static_cast<uint32>(index);
        if (maps_->Maps()[map].clipmap) {
            LinkClipmap(map);
        } else {
            LinkMips(map);
        }
    }
}

void VirtualShadowMaskPages::LinkClipmap(uint32 map) noexcept {
    constexpr int32 Pages = static_cast<int32>(VirtualShadowMapPages);
    if (maps_->Maps()[map].stepsLeft == 0) {
        return;
    }

    const IntVec2 offset = maps_->Maps()[map].nextOffset;
    for (int32 y = 0; y < Pages; ++y) {
        for (int32 x = 0; x < Pages; ++x) {
            const IntVec2 next((x >> 1) + offset.x, (y >> 1) + offset.y);
            if (IsInMap(0, next)) {
                LinkCell(words_[CellOf(map, 0, IntVec2(x, y))], words_[CellOf(map + 1, 0, next)]);
            }
        }
    }
}

void VirtualShadowMaskPages::LinkMips(uint32 map) noexcept {
    for (uint32 mip = VirtualShadowMipCount - 1; mip-- > maps_->Maps()[map].firstMip;) {
        const int32 pages = static_cast<int32>(VirtualShadowMapPages >> mip);
        for (int32 y = 0; y < pages; ++y) {
            for (int32 x = 0; x < pages; ++x) {
                LinkCell(words_[CellOf(map, mip, IntVec2(x, y))],
                         words_[CellOf(map, mip + 1, IntVec2(x >> 1, y >> 1))]);
            }
        }
    }
}

bool VirtualShadowMaskPages::CopyWithDraws(VirtualShadowMaskPages& out) const noexcept {
    using namespace virtual_shadow_mask_pages;
    out.maps_ = maps_;
    out.world_ = world_;
    out.pageCount_ = pageCount_;
    out.words_.Clear();
    out.depths_.Clear();
    out.records_.Clear();
    if (!out.words_.TryAppend(words_.View()) || !out.depths_.TryAppend(depths_.View()) ||
        !out.records_.TryResize(usize{PoolPages} * VirtualShadowRecordWords)) {
        return false;
    }

    const usize tableWords = maps_->Blocks().Size() * VirtualShadowBlockCells;
    for (usize index = 0; index < tableWords; ++index) {
        uint32& cell = out.words_[index];
        if ((cell & VirtualShadowTableHere) != 0) {
            cell |= DrawBits[SlotOf(cell) % DrawKinds];
        }
    }

    // 정적 층을 쓰는 맵을 시험이 정한다. 판마다 광원을 바꿔, 이어서 몇 번 바뀐 광원의 맵에는 정적
    // 층이 없다.
    for (usize map = 0; map < maps_->Maps().Size(); ++map) {
        uint32& flags =
            out.words_[tableWords + map * VirtualShadowMapWords + VirtualShadowMapFlags];
        flags = UsesStaticLayer(map) ? flags | VirtualShadowMapStaticLayer
                                     : flags & ~VirtualShadowMapStaticLayer;
    }

    // 기록의 다른 bit를 잘못 읽으면 드러나게 나머지를 채운다.
    for (uint32 slot = 0; slot < PoolPages; ++slot) {
        out.records_[usize{slot} * VirtualShadowRecordWords + VirtualShadowRecordState] =
            slot % DrawKinds == DrawKinds - 1 ? VirtualShadowDynamicClean
                                              : ~VirtualShadowDynamicClean;
    }

    return true;
}

VirtualShadowMaskPages::Draw VirtualShadowMaskPages::DrawOf(uint32 map, uint32 mip,
                                                            const IntVec2& page) const noexcept {
    using namespace virtual_shadow_mask_pages;
    const uint32 kind = SlotOf(words_[CellOf(map, mip, page)]) % DrawKinds;
    if (kind == 0) {
        return Draw::Kept;
    }

    // 정적 층이 없으면 움직이는 물체의 층이 전부다.
    if (kind == 2 || !UsesStaticLayer(map)) {
        return Draw::Redrawn;
    }

    return kind == 1 ? Draw::Moving : Draw::Kept;
}

render::virtual_shadow_rays::Page VirtualShadowMaskPages::Find(uint32 map, uint32 mip,
                                                               const IntVec2& page) const noexcept {
    const uint32 cell = words_[CellOf(map, mip, page)];
    render::virtual_shadow_rays::Page found;
    found.found = (cell & VirtualShadowTableAny) != 0;
    found.coarser = (cell & VirtualShadowTableHere) != 0
                        ? 0
                        : (cell >> VirtualShadowTableStepShift) & VirtualShadowTableStepMask;
    return found;
}

double VirtualShadowMaskPages::LoadDepth(uint32 map, uint32 mip,
                                         const IntVec2& texel) const noexcept {
    using namespace virtual_shadow_mask_pages;
    constexpr int32 PageSize = static_cast<int32>(VirtualShadowPageTexels);
    const uint32 cell = words_[CellOf(map, mip, IntVec2(texel.x / PageSize, texel.y / PageSize))];
    const uint32 poolX = ((cell >> VirtualShadowTablePageXShift) & VirtualShadowTablePageMask) *
                             VirtualShadowPageTexels +
                         static_cast<uint32>(texel.x % PageSize);
    const uint32 poolY = ((cell >> VirtualShadowTablePageYShift) & VirtualShadowTablePageMask) *
                             VirtualShadowPageTexels +
                         static_cast<uint32>(texel.y % PageSize);
    return static_cast<double>(
        platform::BitCast<float>(depths_[usize{poolY} * PoolTexels + poolX]));
}

} // namespace sandbox
