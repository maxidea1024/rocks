// 가상 그림자의 풀에 그리는 정점 셰이더가 창 하나를 준비한다(Docs/Design/VirtualShadows 5.4·5.5절). Polyte와 보통 메시가 함께
// 쓴다. 파라미터 묶음이 virtualShadowMaps, virtualShadowTable, virtualShadowDepths를 먼저 선언해야 한다.
//
// 사용 예:
//   const VirtualShadowTarget target = VirtualShadowTargetOf(window);
//   varyings.position = VirtualShadowTargetClip(target, translated);
//   // 픽셀 셰이더에는 창의 word와 target.table을 넘긴다. 화소마다 맵 자료를 다시 읽지 않는다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowCommon.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowWrite.rsh"

struct VirtualShadowTarget {
    VirtualShadowWindow window;
    // 이 맵과 mip의 표가 시작하는 자리다.
    uint table;
    bool isOrthographic;
};

VirtualShadowTarget VirtualShadowTargetOf(VirtualShadowWindow window) {
    const VirtualShadowPageMap map = LoadVirtualShadowMap(window.map);
    VirtualShadowTarget target;
    target.window = window;
    target.table = map.table + VirtualShadowCellOf(map.firstMip, window.mip, uint2(0u, 0u));
    target.isOrthographic = (map.flags & VirtualShadowMapClipmap) != 0u;
    return target;
}

// 화면의 카메라에서 잰 위치를 창에 놓는다.
float4 VirtualShadowTargetClip(VirtualShadowTarget target, float3 translated) {
    precise float4 clip = VirtualShadowClipOf(target.window.map, translated);
    if (target.isOrthographic) {
        clip = VirtualShadowClampNear(clip);
    }

    return VirtualShadowWindowClip(target.window, clip);
}
