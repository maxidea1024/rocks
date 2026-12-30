// 물체가 그림자 맵의 그릴 페이지와 겹치는지 본다(Docs/Design/VirtualShadows 5.2절). Polyte의 인스턴스, 노드, cluster와 보통
// 메시의 인스턴스가 같은 함수를 쓴다.
//
// include하기 전에 파라미터 묶음이 virtualShadowMaps와 virtualShadowFlags(raw)를 선언해야 한다.
//
// 사용 예:
//   const VirtualShadowOverlap overlap = FindVirtualShadowOverlap(map, data, mip, rect.pixels, uncached);
//   if (overlap.visible) { ... overlap.pages의 페이지에 그린다 ... }
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowCommon.rsh"

// 거친 페이지뿐인 자리에서 빼는 물체의 반지름(texel)이다: 정적 물체, 움직이는 보통 메시, 움직이는 Polyte.
static const float VirtualShadowCoarseStaticRadius = 1.0;
static const float VirtualShadowCoarseDynamicRadius = 16.0;
static const float VirtualShadowCoarsePolyteRadius = 4.0;

struct VirtualShadowOverlap {
    // 그릴 페이지와 겹칠 수 있다. 틀리면 그려질 화소가 없다.
    bool visible;
    // 겹치는 자리에 화소가 직접 읽는 페이지가 있을 수 있다.
    bool detail;
    // 그릴 페이지 사각형으로 자른 페이지(왼쪽 위 xy, 오른쪽 아래 zw — 양 끝을 포함한다)다.
    uint4 pages;
};

// 맵과 mip의 페이지 사각형(양 끝을 포함한다)이다. 비었으면 x가 z보다 크다. kind는 VirtualShadowRect*다.
uint4 LoadVirtualShadowRect(uint mapNumber, uint mip, uint kind) {
    const uint base = mapNumber * VirtualShadowMapRectWords +
                      (mip * VirtualShadowRectKinds + kind) * VirtualShadowRectWords;
    const uint4 words = virtualShadowFlags.Load4(base * 4u);
    return words.z == 0u ? uint4(1u, 1u, 0u, 0u)
                         : uint4(VirtualShadowMapPages - words.xy, words.zw - 1u);
}

// pages(양 끝을 포함한다)의 플래그를 모은다. 사각형이 2 × 2칸 안에 드는 단을 읽으므로 둘레의 것이 섞일 수 있다. 빠지는 것은
// 없다.
uint GatherVirtualShadowFlags(VirtualShadowPageMap map, uint mip, uint4 pages) {
    const uint2 size = pages.zw - pages.xy;
    const uint largest = max(size.x, size.y);
    uint level = largest <= 1u ? 0u : firstbithigh(largest);
    level += any((pages.zw >> level) - (pages.xy >> level) > 1u) ? 1u : 0u;
    const uint start = VirtualShadowFlagsStart(map, mip);
    const uint4 cells = pages >> level;
    uint flags = 0u;
    [loop] for (uint y = cells.y; y <= cells.w; ++y) {
        [loop] for (uint x = cells.x; x <= cells.z; ++x) {
            flags |= virtualShadowFlags.Load((start + VirtualShadowCellOf(mip, mip + level, uint2(x, y))) * 4u);
        }
    }

    return flags;
}

// texels는 물체가 그 mip에서 덮는 texel 사각형(양 끝을 포함한다), uncached는 그리려는 층의 플래그
// (VirtualShadowPage*Uncached)다.
VirtualShadowOverlap FindVirtualShadowOverlap(uint mapNumber, VirtualShadowPageMap map, uint mip, uint4 texels,
                                              uint uncached) {
    const uint4 drawn = LoadVirtualShadowRect(mapNumber, mip, VirtualShadowRectDraw);
    const uint4 covered = texels >> VirtualShadowPageShift;
    VirtualShadowOverlap overlap;
    overlap.pages = uint4(max(covered.xy, drawn.xy), min(covered.zw, drawn.zw));
    overlap.visible = all(overlap.pages.xy <= overlap.pages.zw);
    overlap.detail = false;
    if (overlap.visible) {
        const uint flags = GatherVirtualShadowFlags(map, mip, overlap.pages);
        overlap.visible = (flags & uncached) != 0u;
        overlap.detail = (flags & VirtualShadowPageDetail) != 0u;
    }

    return overlap;
}

// 이 크기의 물체를 그리는가다. radius는 물체 전체의 투영한 반지름(texel), coarseRadius는 위의 문턱이다.
bool VirtualShadowDrawsSize(VirtualShadowPageMap map, bool detail, float radius, float coarseRadius) {
    // 캐시하는 맵에서는 빼지 않는다. 작은 물체가 모여 만든 그림자가 캐시에서 영영 빠진다.
    const bool cached = (map.flags & VirtualShadowMapStaticLayer) != 0u;
    return (detail || radius >= coarseRadius) && (cached || radius * 2.0 >= 1.0);
}
