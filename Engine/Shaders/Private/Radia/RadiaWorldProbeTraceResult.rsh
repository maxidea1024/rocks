// world probe의 광선 하나를 고르고 가져온 빛을 적는 부분이다(Docs/Design/Renderer 37.5n절 6). 거리장을 추적하는
// RadiaWorldProbeTrace.rsf와 광선 추적 장면에 쏘는 RadiaWorldProbeRayTrace.rsf가 함께 쓴다. 저장하는 빛은 surface cache와
// 같은 고정 노출을 곱한 값이다.
//
// 사용 예:
//   RadiaWorldProbeTrace trace;
//   if (LoadRadiaWorldProbeRay(groupId, groupThreadId, trace)) {
//       ... // 맞으면 surface cache의 값, 못 맞으면 RadiaWorldProbeSky(trace.direction)
//       StoreRadiaWorldProbeRay(trace, radiance, distanceAlong);
//   }
#pragma once

#include "/Engine/Private/Radia/RadiaWorldProbeCommon.rsh"

#include "/Engine/Private/Radia/RadiaLightingCommon.rsh"
#include "/Engine/Private/Radia/RadiaSkyRadiance.rsh"
#include "/Engine/Private/Radia/RadiaWorldProbeRays.rsh"

struct RadiaWorldProbeTrace {
    // probe의 가운데(카메라에 상대적인 world, cm)와 단위 벡터, 맞기 시작하는 거리다.
    float3 start;
    float3 direction;
    float startDistance;
    // atlas의 자리와, 광선 하나가 덮는 texel의 한 변이다.
    uint2 texel;
    uint stride;
};

// 이 thread가 맡은 광선이다. 없으면 거짓이다.
bool LoadRadiaWorldProbeRay(uint3 groupId, uint3 groupThreadId, out RadiaWorldProbeTrace trace) {
    trace = (RadiaWorldProbeTrace)0;
    const uint index = UnwrapLinearGroupId(groupId);
    const bool inside = index < radiaWorldProbeWork.Load(RadiaWorldProbeWorkTiles * 4u);
    if (inside) {
        const uint packed = radiaWorldProbeTiles.Load(index * 4u);
        const uint2 tile = uint2(packed >> RadiaWorldProbeTileXShift, packed >> RadiaWorldProbeTileYShift) &
                           RadiaWorldProbeTileMask;
        const RadiaWorldProbeTraceEntry entry = LoadRadiaWorldProbeTrace(packed & RadiaWorldProbeTileTraceMask);
        const uint rays = RadiaWorldProbeRoot.worldProbeGrid.w;
        const uint2 cell = tile * RadiaWorldProbeTileRays + groupThreadId.xy;
        const RadiaWorldProbeClipmap placed = LoadRadiaWorldProbeClipmap(entry.place.clipmap);
        trace.stride = entry.coarse ? 2u : 1u;
        trace.direction = RadiaWorldProbeRayDirection(cell, rays / trace.stride);
        trace.start = RadiaWorldProbePosition(placed, entry.place.cell);
        trace.startDistance = placed.startDistance;
        trace.texel = RadiaWorldProbeSlot(entry.probe) * rays + cell * trace.stride;
    }

    return inside;
}

// 아무것도 맞지 않은 광선이 가져오는 하늘이다. 거리는 RadiaWorldProbeMissDistance다.
float3 RadiaWorldProbeSky(float3 direction) {
    return RadiaSkyRadiance(direction, 0.0) * RadiaWorldProbeRoot.worldProbeTrace.z;
}

void StoreRadiaWorldProbeRay(RadiaWorldProbeTrace trace, float3 radiance, float distanceAlong) {
    const float3 stored = QuantizeRadiaLighting(radiance, trace.texel, RadiaWorldProbeRoot.worldProbeUpdate.x);
    [loop]
    for (uint copy = 0u; copy < trace.stride * trace.stride; ++copy) {
        const uint2 target = trace.texel + uint2(copy & 1u, copy >> 1u);
        radiaWorldProbeTracedRadianceTarget[target] = stored;
        radiaWorldProbeHitDistanceTarget[target] = distanceAlong;
    }
}
