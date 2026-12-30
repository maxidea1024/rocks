// 가상 그림자의 페이지 창(Docs/Design/VirtualShadows 5.4절)을 싸고 푼다. 배치는 Shared/PolyteCullLayout.h다. 창은 맵의
// 페이지를 가로세로 많아야 4개씩 덮고, 창 하나가 512 × 512 화소에 그려진다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Shared/VirtualShadowPageLayout.h"

struct PolyteWindow {
    // 처음 페이지와 페이지 수다.
    uint2 page;
    uint2 pages;
    // 쓰는 층(VirtualShadowPool*Layer)이다.
    uint layer;
    uint mip;
    uint map;
};

uint2 EncodePolyteWindow(PolyteWindow window) {
    const uint2 size = window.pages - 1u;
    return uint2(window.page.x | (window.page.y << PolyteWindowPageYShift) | (size.x << PolyteWindowWidthShift) |
                     (size.y << PolyteWindowHeightShift) | (window.layer << PolyteWindowLayerShift) |
                     (window.mip << PolyteWindowMipShift),
                 window.map);
}

PolyteWindow DecodePolyteWindow(uint2 words) {
    PolyteWindow window;
    window.page = uint2(words.x, words.x >> PolyteWindowPageYShift) & PolyteWindowPageMask;
    window.pages =
        (uint2(words.x >> PolyteWindowWidthShift, words.x >> PolyteWindowHeightShift) & PolyteWindowSizeMask) + 1u;
    window.layer = (words.x >> PolyteWindowLayerShift) & 1u;
    window.mip = (words.x >> PolyteWindowMipShift) & PolyteWindowMipMask;
    window.map = words.y;
    return window;
}

// 맵의 clip 좌표를 창의 clip 좌표로 옮긴다. 창은 맵의 가로세로 VirtualShadowSmallWindowPages 페이지를 덮는다. clip에
// 1차인 식이라 행렬의 행마다 불러 투영을 옮겨도 된다.
float4 VirtualShadowWindowClip(PolyteWindow window, float4 clip) {
    const float side = float(VirtualShadowMapPages >> window.mip);
    const float scale = side / float(VirtualShadowSmallWindowPages);
    // 창의 가운데가 맵의 가운데에서 떨어진 만큼(창의 ndc)이다.
    const float2 offset =
        scale - 1.0 - float2(window.page) * (2.0 / float(VirtualShadowSmallWindowPages));
    precise float4 result = clip;
    result.xy = clip.xy * scale + clip.w * float2(offset.x, -offset.y);
    return result;
}

// 보이는 목록의 용량에서 창이 시작하는 word다.
uint PolyteWindowStart(uint visibleCapacity) {
    return visibleCapacity * (PolyteItemWords + PolyteVoxelDrawWords);
}
