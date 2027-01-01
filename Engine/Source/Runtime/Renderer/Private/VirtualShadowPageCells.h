#pragma once

#include <Base/Types.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>

// 가상 그림자의 표와 플래그 피라미드에서 칸의 자리를 센다. CPU 기준 구현들이 함께 쓴다. 셰이더의
// 닫힌 식(VirtualShadowCommon.rsh)과 달리 앞의 단들을 하나씩 더한다.
namespace rocks::render::virtual_shadow_cells {

namespace layout = virtual_shadow_layout;

// mip에서 맵 한 변의 페이지 수다.
inline uint32 SideOf(uint32 mip) noexcept {
    return layout::VirtualShadowMapPages >> mip;
}

// 페이지 표에서 그 페이지의 칸이다.
inline uint32 CellOf(const VirtualShadowMap& map, uint32 mip, uint32 x, uint32 y) noexcept {
    return map.table + VirtualShadowMipOffset(map.firstMip, mip) + y * SideOf(mip) + x;
}

// 맵의 가장 성긴 mip이다. 방향광의 단계는 mip이 하나뿐이다.
inline uint32 LastMipOf(const VirtualShadowMap& map) noexcept {
    return map.clipmap ? 0 : layout::VirtualShadowMipCount - 1;
}

// mip의 플래그 피라미드에서 page를 덮는 level(mip 이상) 칸의 자리다.
inline uint32 FlagCellOf(const VirtualShadowMap& map, uint32 mip, uint32 level, uint32 x,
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

} // namespace rocks::render::virtual_shadow_cells
