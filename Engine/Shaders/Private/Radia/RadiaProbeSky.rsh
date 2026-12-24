// probe의 광선이 읽는 하늘이다(Docs/Design/Renderer 37.5m절 4, UE LumenTracingCommon.ush ApplySkylightToTraceResult·
// GetSkylightLeaking). sky light의 cube에서 읽고, 화면의 노출을 곱한 값이다.
#pragma once

#include "/Engine/Private/Lighting/SkyLightingCube.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

// 맞은 광선에 더하는 하늘의 거칠기다. 새는 빛은 방향이 뚜렷하지 않아야 한다.
static const float RadiaProbeLeakRoughness = 0.3;

float3 RadiaProbeSky(float3 direction, float roughness) {
    float3 sky = float3(0.0, 0.0, 0.0);
    if (SkyLightingPresent()) {
        sky = SkyLightingCubeReflection(radiaSkyCube, radiaSkyCubeSampler, direction, roughness) * preExposure;
    }

    return sky;
}

// 막힌 광선에도 조금 더하는 하늘이다. 가까이서 막힐수록 줄인다.
float3 RadiaProbeSkyLeak(float3 direction, float distanceAlong) {
    const uint3 packed = uint3(RadiaProbeRoot.probeFeedback.z & 65535u, RadiaProbeRoot.probeFeedback.z >> 16u,
                               RadiaProbeRoot.probeFeedback.w);
    const float3 amount = f16tof32(packed) * saturate(distanceAlong / RadiaProbeRoot.probeScale.z);
    float3 sky = float3(0.0, 0.0, 0.0);
    if (any(amount > 0.0)) {
        sky = RadiaProbeSky(direction, RadiaProbeLeakRoughness) * amount;
    }

    return sky;
}
