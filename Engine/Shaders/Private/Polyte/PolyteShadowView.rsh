// 가상 그림자에 그리는 view가 어느 맵의 어느 mip인지 읽는다(Docs/Design/VirtualShadows 5.2절, 배치는 Shared/PolyteCullLayout.h).
// polyteViews와 virtualShadowMaps를 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowCommon.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"

// view가 그리는 맵과 mip이다.
struct PolyteShadowView {
    uint map;
    uint mip;
    VirtualShadowPageMap data;
};

PolyteShadowView LoadPolyteShadowView(uint view) {
    const uint word = (uint)polyteViews[view * PolyteViewFloat4Count + PolyteViewPreviousCameraLow].w;
    PolyteShadowView result;
    result.map = word / PolyteViewMapScale;
    result.mip = word % PolyteViewMapScale;
    result.data = LoadVirtualShadowMap(result.map);
    return result;
}
