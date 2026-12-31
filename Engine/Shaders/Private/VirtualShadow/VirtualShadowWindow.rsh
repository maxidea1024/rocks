// 가상 그림자에 그리는 창이다(Docs/Design/VirtualShadows 5.3절). 창은 맵의 페이지 몇 개를 덮는 정사각형이고 pass의 그 자리에
// 겹쳐 그린다. 목록에 적는 배치는 둘이다: Polyte/PolyteWindow.rsh와 VirtualShadow/VirtualShadowMeshWindow.rsh.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/VirtualShadowPageLayout.h"

struct VirtualShadowWindow {
    // 처음 페이지와 그릴 페이지 수다.
    uint2 page;
    uint2 pages;
    // 창의 한 변(페이지)이다. pages보다 작지 않다.
    uint span;
    // 쓰는 층(VirtualShadowPool*Layer)이다.
    uint layer;
    uint mip;
    uint map;
};

// 맵의 clip 좌표를 창의 clip 좌표로 옮긴다. clip에 1차인 식이라 행렬의 행마다 불러 투영을 옮겨도 된다.
float4 VirtualShadowWindowClip(VirtualShadowWindow window, float4 clip) {
    const float side = float(VirtualShadowMapPages >> window.mip);
    const float scale = side / float(window.span);
    // 창의 가운데가 맵의 가운데에서 떨어진 만큼(창의 ndc)이다.
    const float2 offset = scale - 1.0 - float2(window.page) * (2.0 / float(window.span));
    precise float4 result = clip;
    result.xy = clip.xy * scale + clip.w * float2(offset.x, -offset.y);
    return result;
}
