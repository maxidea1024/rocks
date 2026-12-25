// probe의 광선이 읽는 하늘이다(Docs/Design/Renderer 37.5m절 4, UE LumenTracingCommon.ush ApplySkylightToTraceResult·
// GetSkylightLeaking). sky light의 cube에서 읽고, 화면의 노출을 곱한 값이다.
#pragma once

#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Private/Radia/RadiaSkyRadiance.rsh"

float3 RadiaProbeSky(float3 direction, float roughness) {
    return RadiaSkyRadiance(direction, roughness) * preExposure;
}

// 막힌 광선에도 조금 더하는 하늘이다. 가까이서 막힐수록 줄인다.
float3 RadiaProbeSkyLeak(float3 direction, float distanceAlong) {
    const uint3 packed = uint3(RadiaProbeRoot.probeFeedback.z & 65535u, RadiaProbeRoot.probeFeedback.z >> 16u,
                               RadiaProbeRoot.probeFeedback.w);
    return RadiaSkyLeak(direction, distanceAlong, f16tof32(packed), RadiaProbeRoot.probeScale.z) * preExposure;
}
