// voxel의 brick을 놓을 그림자 맵이다(Docs/Design/VirtualShadows 5.4절과 12.3절). 하드웨어의 voxel 칸과 소프트웨어 래스터가
// 함께 쓴다. virtualShadowMaps를 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Polyte/PolyteVoxel.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowTarget.rsh"

struct PolyteShadowBrickMap {
    // 맵의 원점에서 잰 위치 → 맵의 clip이다.
    float4x4 toClip;
    // 화면의 카메라에서 잰 맵의 원점이다.
    float3 origin;
    // 직교인가(1)와, 직교면 view 깊이 1 cm마다의 device Z, 원근이면 가까운 면의 거리다.
    float2 projection;
};

PolyteBrickProjection PolyteShadowBrickProjection(float2 packed) {
    PolyteBrickProjection projection;
    projection.isOrthographic = packed.x != 0.0;
    projection.nearClip = !projection.isOrthographic;
    projection.nearPlane = packed.y;
    // 원근의 clip.z는 늘 가까운 면의 거리다.
    projection.depthTerms = projection.isOrthographic ? float2(packed.y, 0.0) : float2(0.0, packed.y);
    return projection;
}

PolyteShadowBrickMap LoadPolyteShadowBrickMap(VirtualShadowTarget target) {
    const uint base = target.window.map * VirtualShadowMapWords * 4u;
    PolyteShadowBrickMap map;
    map.toClip = float4x4(asfloat(virtualShadowMaps.Load4(base)), asfloat(virtualShadowMaps.Load4(base + 16u)),
                          asfloat(virtualShadowMaps.Load4(base + 32u)), asfloat(virtualShadowMaps.Load4(base + 48u)));
    map.origin = asfloat(virtualShadowMaps.Load3(base + VirtualShadowMapOrigin * 4u));
    // 직교의 깊이는 가까울수록 크므로 view 깊이로는 줄어든다.
    const float depthScale = length(float3(map.toClip[0].z, map.toClip[1].z, map.toClip[2].z));
    map.projection = target.isOrthographic ? float2(1.0, -depthScale) : float2(0.0, map.toClip[3].z);
    return map;
}
