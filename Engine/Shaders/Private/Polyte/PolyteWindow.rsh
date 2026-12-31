// 가상 그림자의 페이지 창(Docs/Design/VirtualShadows 5.4절)을 싸고 푼다. 배치는 Shared/PolyteCullLayout.h다. 창은 맵의
// 페이지를 가로세로 많아야 4개씩 덮고, 창 하나가 512 × 512 화소에 그려진다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Private/VirtualShadow/VirtualShadowWindow.rsh"

uint2 EncodePolyteWindow(VirtualShadowWindow window) {
    const uint2 size = window.pages - 1u;
    return uint2(window.page.x | (window.page.y << PolyteWindowPageYShift) | (size.x << PolyteWindowWidthShift) |
                     (size.y << PolyteWindowHeightShift) | (window.layer << PolyteWindowLayerShift) |
                     (window.mip << PolyteWindowMipShift),
                 window.map);
}

VirtualShadowWindow DecodePolyteWindow(uint2 words) {
    VirtualShadowWindow window;
    window.page = uint2(words.x, words.x >> PolyteWindowPageYShift) & PolyteWindowPageMask;
    window.pages =
        (uint2(words.x >> PolyteWindowWidthShift, words.x >> PolyteWindowHeightShift) & PolyteWindowSizeMask) + 1u;
    window.span = VirtualShadowSmallWindowPages;
    window.layer = (words.x >> PolyteWindowLayerShift) & 1u;
    window.mip = (words.x >> PolyteWindowMipShift) & PolyteWindowMipMask;
    window.map = words.y;
    return window;
}

// 보이는 목록의 용량에서 창이 시작하는 word다.
uint PolyteWindowStart(uint visibleCapacity) {
    return visibleCapacity * (PolyteItemWords + PolyteVoxelDrawWords);
}
