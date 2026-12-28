// 조명 view의 카메라 차이다(Docs/Design/Renderer 37.5h절). 카드와 광원은 공유 상수 View(표의 0번 view)의 카메라에,
// 거리장과 광선 추적 장면은 추적하는 view의 카메라에 상대적이다.
//
// include하기 전에 Buffer<float4> radiaLightingViews를 선언해야 한다.
#pragma once

#include "/Engine/Shared/RadiaLightingLayout.h"

// 0번 view의 카메라에 상대적인 위치에 더하면 view번째 view의 카메라에 상대적인 위치다.
float3 RadiaLightingViewOffset(uint view) {
    const uint base = view * RadiaLightingViewFloat4Count;
    return (radiaLightingViews.Load(RadiaLightingViewCameraHigh).xyz -
            radiaLightingViews.Load(base + RadiaLightingViewCameraHigh).xyz) +
           (radiaLightingViews.Load(RadiaLightingViewCameraLow).xyz -
            radiaLightingViews.Load(base + RadiaLightingViewCameraLow).xyz);
}
