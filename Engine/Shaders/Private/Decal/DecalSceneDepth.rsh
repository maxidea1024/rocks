// decal pass가 장면 깊이에서 위치와 면 법선을 구하는 함수다(Docs/Design/Renderer 53.7절 FU7 — UE
// ReconstructNormalFromDepthBuffer). CPU 기준은 C++ Renderer/SceneSupply.h SceneGeometricNormal이다.
//
// View 상수와 메시 pass 파라미터 sceneDepth를 읽으므로 MaterialPassSupply.rsh 뒤에 include한다.
#pragma once

#include "/Engine/Private/Common/DeviceDepthSlope.rsh"

// 픽셀 위치와 device Z의 카메라 기준 world 위치다.
float3 DecalTranslatedWorldAt(float2 svPosition, float deviceZ) {
    const float2 viewUv = (svPosition - viewRectMin) * invRenderSize;
    const float2 ndc = float2(viewUv.x * 2.0 - 1.0, 1.0 - viewUv.y * 2.0);
    const float4 world = mul(float4(ndc, deviceZ, 1.0), clipToTranslatedWorld);
    return world.xyz / world.w;
}

// 깊이로 되살린 면 법선이다(world, 카메라 쪽). 화면에서 평면의 device Z는 선형이라 평면에서는 정확하다.
float3 DecalGeometricNormal(int2 texel) {
    const float centerZ = sceneDepth.Load(int3(texel, 0));
    const float2 center = float2(texel) + 0.5;
    const float3 origin = DecalTranslatedWorldAt(center, centerZ);
    const float rightZ = centerZ + DeviceDepthSlope(sceneDepth, texel, int2(1, 0), centerZ);
    const float downZ = centerZ + DeviceDepthSlope(sceneDepth, texel, int2(0, 1), centerZ);
    const float3 right = DecalTranslatedWorldAt(center + float2(1.0, 0.0), rightZ) - origin;
    const float3 down = DecalTranslatedWorldAt(center + float2(0.0, 1.0), downZ) - origin;
    return normalize(cross(right, down));
}
