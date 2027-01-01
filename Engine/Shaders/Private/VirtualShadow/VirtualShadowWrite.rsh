// 창에 그린 화소를 가상 그림자의 풀에 쓴다(Docs/Design/VirtualShadows 5.3·5.4절). 파라미터 묶음이 virtualShadowTable(raw)과
// virtualShadowDepths(Texture2DArray<uint> UAV)를 먼저 선언해야 한다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowWindow.rsh"

// 가까운 면보다 앞을 그 면에 누른다. 직교 맵만 부른다(2.1절).
float4 VirtualShadowClampNear(float4 clip) {
    clip.z = min(clip.z, clip.w);
    return clip;
}

// position은 창의 화소, depth는 맵의 깊이(가까울수록 크다), tableStart는 이 맵과 mip의 칸이 시작하는 자리다.
// 그려도 되는 페이지가 아니면 아무것도 하지 않는다.
void WriteVirtualShadowDepth(VirtualShadowWindow window, uint tableStart, uint2 position, float depth) {
    const uint2 local = position >> VirtualShadowPageShift;
    // 창보다 좁은 범위 밖은 다른 페이지이거나 맵 밖이다.
    if (any(local >= window.pages)) {
        return;
    }

    const uint2 page = window.page + local;
    const uint entry = virtualShadowTable.Load(
        (tableStart + page.y * (VirtualShadowMapPages >> window.mip) + page.x) * 4u);
    const uint draws = window.layer == VirtualShadowPoolStaticLayer ? VirtualShadowTableDrawStatic
                                                                    : VirtualShadowTableDrawDynamic;
    if ((entry & draws) != 0u) {
        const uint2 place = uint2(entry >> VirtualShadowTablePageXShift, entry >> VirtualShadowTablePageYShift) &
                            VirtualShadowTablePageMask;
        const uint2 texel = place * VirtualShadowPageTexels + (position & (VirtualShadowPageTexels - 1u));
        InterlockedMax(virtualShadowDepths[uint3(texel, window.layer)], asuint(depth));
    }
}
