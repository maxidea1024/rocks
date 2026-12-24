// Radia의 광선이 빗나갔을 때 읽는 하늘이다(Docs/Design/Renderer 37.5m절 4, UE LumenTracingCommon.ush
// ApplySkylightToTraceResult·GetSkylightLeaking).
//
// include하기 전에 SkyLightConstants를 쓰는 셰이더여야 하고, TextureCube radiaSkyCube와 짝 샘플러를 선언해야 한다.
#pragma once

#include "/Engine/Private/Lighting/SkyLightingCube.rsh"

// 막힌 광선에 더하는 하늘의 거칠기다. 새는 빛은 방향이 뚜렷하지 않아야 한다.
static const float RadiaSkyLeakRoughness = 0.3;

// 노출을 곱하지 않은 밝기다. sky light가 없으면 0이다.
float3 RadiaSkyRadiance(float3 direction, float roughness) {
    float3 sky = float3(0.0, 0.0, 0.0);
    if (SkyLightingPresent()) {
        sky = SkyLightingCubeReflection(radiaSkyCube, radiaSkyCubeSampler, direction, roughness);
    }

    return sky;
}

// 막힌 광선에도 조금 더하는 하늘이다. amount는 채널마다의 비율이고, 막힌 거리(cm)가 fullDistance보다 가까우면 줄인다.
float3 RadiaSkyLeak(float3 direction, float distanceAlong, float3 amount, float fullDistance) {
    const float3 share = amount * saturate(distanceAlong / fullDistance);
    float3 sky = float3(0.0, 0.0, 0.0);
    if (any(share > 0.0)) {
        sky = RadiaSkyRadiance(direction, RadiaSkyLeakRoughness) * share;
    }

    return sky;
}
