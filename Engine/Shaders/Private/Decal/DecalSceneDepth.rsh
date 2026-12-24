// decal pass가 장면 깊이에서 위치와 면 법선을 구하는 함수다(Docs/Design/Renderer 53.7절 FU7 — UE
// ReconstructNormalFromDepthBuffer). CPU 기준은 C++ Renderer/SceneSupply.h SceneGeometricNormal이다.
//
// View 상수와 메시 pass 파라미터 sceneDepth를 읽으므로 MaterialPassSupply.rsh 뒤에 include한다.
#pragma once

// 픽셀 위치와 device Z의 카메라 기준 world 위치다.
float3 DecalTranslatedWorldAt(float2 svPosition, float deviceZ) {
    const float2 viewUv = (svPosition - viewRectMin) * invRenderSize;
    const float2 ndc = float2(viewUv.x * 2.0 - 1.0, 1.0 - viewUv.y * 2.0);
    const float4 world = mul(float4(ndc, deviceZ, 1.0), clipToTranslatedWorld);
    return world.xyz / world.w;
}

// 한 축의 device Z 차이다. 두 이웃 가운데 가운데와 가까운 쪽을 쓴다(다른 면에 걸친 이웃을 피한다). view
// 사각형 밖 이웃은 쓰지 않는다.
float DecalDeviceZDelta(int2 texel, int2 axis, float centerZ) {
    const int2 rectMin = int2(viewRectMin);
    const int2 rectMax = rectMin + int2(renderSize);
    const int2 before = texel - axis;
    const int2 after = texel + axis;
    const float beforeDelta = centerZ - sceneDepth.Load(int3(max(before, rectMin), 0));
    const float afterDelta = sceneDepth.Load(int3(min(after, rectMax - 1), 0)) - centerZ;
    const bool hasBefore = all(before >= rectMin);
    const bool hasAfter = all(after < rectMax);
    const bool usesAfter = hasAfter && (!hasBefore || abs(afterDelta) < abs(beforeDelta));
    return usesAfter ? afterDelta : beforeDelta;
}

// 깊이로 되살린 면 법선이다(world, 카메라 쪽). 화면에서 평면의 device Z는 선형이라 평면에서는 정확하다.
float3 DecalGeometricNormal(int2 texel) {
    const float centerZ = sceneDepth.Load(int3(texel, 0));
    const float2 center = float2(texel) + 0.5;
    const float3 origin = DecalTranslatedWorldAt(center, centerZ);
    const float rightZ = centerZ + DecalDeviceZDelta(texel, int2(1, 0), centerZ);
    const float downZ = centerZ + DecalDeviceZDelta(texel, int2(0, 1), centerZ);
    const float3 right = DecalTranslatedWorldAt(center + float2(1.0, 0.0), rightZ) - origin;
    const float3 down = DecalTranslatedWorldAt(center + float2(0.0, 1.0), downZ) - origin;
    return normalize(cross(right, down));
}
