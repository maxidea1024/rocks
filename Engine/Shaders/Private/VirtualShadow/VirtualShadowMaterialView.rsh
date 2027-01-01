// 가상 그림자의 풀에 그리는 머티리얼이 읽는 view의 값을 맵의 것으로 바꾼다(Docs/Design/VirtualShadows 5.6절). 그림자
// atlas에서 같은 값을 만드는 C++는 Renderer/ShadowViewConstants의 MakeShadowViewConstants다: 뷰 공간은 카메라가 원점이고 축이
// 광원의 축이며, 화면은 맵의 mip 하나다.
//
// MATERIAL_PASS_VIEW_VARIES를 1로 둔 메시 pass와 VirtualShadowCommon.rsh, VirtualShadowWindow.rsh를 먼저 include한다.
#pragma once

// 진입 함수가 머티리얼을 계산하기 전에 한 번 부른다. window.map이 맵 번호다.
void UseVirtualShadowMaterialView(VirtualShadowWindow window) {
    const uint rows = (window.map * VirtualShadowMapWords + VirtualShadowMapClipRows) * 4u;
    const float4 row0 = asfloat(VIRTUAL_SHADOW_MAPS.Load4(rows));
    const float4 row1 = asfloat(VIRTUAL_SHADOW_MAPS.Load4(rows + 16u));
    const float4 row2 = asfloat(VIRTUAL_SHADOW_MAPS.Load4(rows + 32u));
    const float3 axisX = normalize(float3(row0.x, row1.x, row2.x));
    const float3 axisY = normalize(float3(row0.y, row1.y, row2.y));
    // 원근은 clip.w가 광원에서의 깊이다. 직교의 깊이는 가까울수록 크다.
    const float3 depthW = float3(row0.w, row1.w, row2.w);
    const float3 axisZ = any(depthW != 0.0) ? depthW : -normalize(float3(row0.z, row1.z, row2.z));
    MaterialPassViewToTranslatedWorld =
        float4x4(float4(axisX, 0.0), float4(axisY, 0.0), float4(axisZ, 0.0), float4(0.0, 0.0, 0.0, 1.0));
    MaterialPassTranslatedWorldToView = transpose(MaterialPassViewToTranslatedWorld);
    const float size = float(VirtualShadowMapTexels >> window.mip);
    MaterialPassRenderSize = size.xx;
    MaterialPassInvRenderSize = (1.0 / size).xx;
    // SV_Position은 창의 화소다.
    MaterialPassViewRectMin = -float2(window.page * VirtualShadowPageTexels);
    // 물체를 층에 나눈 culling과 같은 값이다.
    MaterialPassWorldOffsetRange = LoadVirtualShadowMapFloat(window.map, VirtualShadowMapWorldOffsetRange);
}

// 이 mip에서 거리 1 cm(직교는 어디서나)에 있는 1 cm의 texel 수다.
float VirtualShadowPixelsPerCentimeter(VirtualShadowWindow window) {
    return 1.0 / (LoadVirtualShadowMapFloat(window.map, VirtualShadowMapTexelSize) * float(1u << window.mip));
}
