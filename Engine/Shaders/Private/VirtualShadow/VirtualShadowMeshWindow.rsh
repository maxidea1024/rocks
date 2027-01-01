// 보통 메시를 가상 그림자에 그리는 창(Docs/Design/VirtualShadows 5.5절)을 싸고 푼다. 배치는
// Shared/VirtualShadowMeshLayout.h다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowWindow.rsh"
#include "/Engine/Shared/VirtualShadowMeshLayout.h"

// pages 페이지가 드는 가장 작은 창의 번호(0부터 VirtualShadowMeshWindowSizes까지)다.
uint VirtualShadowMeshWindowSize(uint2 pages) {
    const uint side = max(pages.x, pages.y);
    return side <= VirtualShadowSmallWindowPages ? 0u : (side <= VirtualShadowMiddleWindowPages ? 1u : 2u);
}

uint VirtualShadowMeshWindowSpan(uint2 pages) {
    const uint size = VirtualShadowMeshWindowSize(pages);
    return size == 0u ? VirtualShadowSmallWindowPages
                      : (size == 1u ? VirtualShadowMiddleWindowPages : VirtualShadowLargeWindowPages);
}

uint2 EncodeVirtualShadowMeshWindow(VirtualShadowWindow window) {
    const uint2 size = window.pages - 1u;
    return uint2(window.page.x | (window.page.y << VirtualShadowMeshWindowPageYShift) |
                     (size.x << VirtualShadowMeshWindowWidthShift) | (size.y << VirtualShadowMeshWindowHeightShift) |
                     (window.layer << VirtualShadowMeshWindowLayerShift) |
                     (window.mip << VirtualShadowMeshWindowMipShift),
                 window.map);
}

VirtualShadowWindow DecodeVirtualShadowMeshWindow(uint2 words) {
    VirtualShadowWindow window;
    window.page = uint2(words.x, words.x >> VirtualShadowMeshWindowPageYShift) & VirtualShadowMeshWindowPageMask;
    window.pages = (uint2(words.x >> VirtualShadowMeshWindowWidthShift, words.x >> VirtualShadowMeshWindowHeightShift) &
                    VirtualShadowMeshWindowSizeMask) +
                   1u;
    window.span = VirtualShadowMeshWindowSpan(window.pages);
    window.layer = (words.x >> VirtualShadowMeshWindowLayerShift) & 1u;
    window.mip = (words.x >> VirtualShadowMeshWindowMipShift) & VirtualShadowMeshWindowMipMask;
    window.map = words.y;
    return window;
}
