// Radia의 광선이 빗나갔을 때 읽는 하늘이다(Docs/Design/Renderer 37.5m절 4, UE LumenTracingCommon.ush
// ApplySkylightToTraceResult).
//
// include하기 전에 SkyLightConstants를 쓰는 셰이더여야 하고, TextureCube radiaSkyCube와 짝 샘플러를 선언해야 한다.
#pragma once

#include "/Engine/Private/Lighting/SkyLightingCube.rsh"

// 노출을 곱하지 않은 밝기다. sky light가 없으면 0이다.
float3 RadiaSkyRadiance(float3 direction, float roughness) {
    float3 sky = float3(0.0, 0.0, 0.0);
    if (SkyLightingPresent()) {
        sky = SkyLightingCubeReflection(radiaSkyCube, radiaSkyCubeSampler, direction, roughness);
    }

    return sky;
}
