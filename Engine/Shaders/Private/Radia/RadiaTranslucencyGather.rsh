// 간접광 볼륨의 칸 하나에서 광선들을 쏘아 밝기의 평균과 밝기 × 방향의 평균을 구하는 CS의 몸통이다(Docs/Design/Renderer
// 37.5p절 4, UE LumenTranslucencyVolumeLighting.usf TranslucencyVolumeTraceVoxelsCS). 거리장을 추적하는
// RadiaTranslucencyTrace.rsf와 광선 추적 장면에 쏘는 RadiaTranslucencyRayTrace.rsf가 함께 쓴다.
//
// 사용 예:
//   RadiaTranslucencyHit FindRadiaTranslucencyHit(float3 start, float3 direction, float reach) { ... }
//
//   [numthreads(8, 8, 1)]
//   void MyTraceCompute(uint3 dispatchThreadId : SV_DispatchThreadID) { GatherRadiaTranslucency(dispatchThreadId.xy); }
#pragma once

#include "/Engine/Private/Radia/RadiaTranslucencyPlace.rsh"
#include "/Engine/Private/Math/ScreenNoise.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/Radia/RadiaSkyRadiance.rsh"
#include "/Engine/Private/Radia/RadiaWorldProbeSampling.rsh"

struct RadiaTranslucencyHit {
    bool found;
    // 볼 수 있는 앞면을 맞았다. 표면 안에서 시작했거나 뒷면을 맞은 광선은 거짓이고 검정이다.
    bool lit;
    float distanceAlong;
    // 맞은 표면에서 나가는 빛(노출을 뺀 값)이다.
    float3 radiance;
};

RadiaTranslucencyHit MakeRadiaTranslucencyMiss() {
    RadiaTranslucencyHit hit;
    hit.found = false;
    hit.lit = false;
    hit.distanceAlong = 0.0;
    hit.radiance = float3(0.0, 0.0, 0.0);
    return hit;
}

// 광선이 reach(cm) 안에서 맞는 표면이다. include하는 .rsf가 정의한다.
RadiaTranslucencyHit FindRadiaTranslucencyHit(float3 start, float3 direction, float reach);

// 광선이 받는 빛이다. 노출을 뺀 값이다.
float3 TraceRadiaTranslucencyRay(float3 start, float3 direction, RadiaWorldProbeCoverage coverage) {
    // 가장 먼 거리가 0이면 추적하지 않는 설정이다(37.5q절).
    const float furthest = RadiaTranslucencyRoot.translucencyTrace.x;
    RadiaTranslucencyHit hit = MakeRadiaTranslucencyMiss();
    if (furthest > 0.0) {
        hit = FindRadiaTranslucencyHit(start, direction,
                                       coverage.covered ? min(furthest, coverage.shortDistance) : furthest);
    }

    const float3 leak = RadiaTranslucencyRoot.translucencyLeak.rgb;
    const float leakDistance = RadiaTranslucencyRoot.translucencyLeak.w;
    float3 radiance = float3(0.0, 0.0, 0.0);
    if (hit.found) {
        if (hit.lit) {
            radiance = hit.radiance + RadiaSkyLeak(direction, hit.distanceAlong, leak, leakDistance);
        }
    } else if (coverage.covered) {
        const RadiaWorldProbeSample light = SampleRadiaWorldProbes(coverage, start, direction);
        radiance = light.radiance;
        if (light.distanceAlong <= RadiaWorldProbeMaxHitDistance) {
            radiance += RadiaSkyLeak(direction, light.distanceAlong, leak, leakDistance);
        }
    } else {
        radiance = RadiaSkyRadiance(direction, 0.0);
    }

    return radiance;
}

void GatherRadiaTranslucency(uint2 texel) {
    if (RadiaTranslucencyInGrid(texel)) {
        const uint3 cell = RadiaTranslucencyCellOf(texel, RadiaTranslucencyCells());
        const bool visible = RadiaTranslucencyVisible(cell);
        float3 average = float3(0.0, 0.0, 0.0);
        float3 moment = float3(0.0, 0.0, 0.0);
        if (visible) {
            const float3 start = RadiaTranslucencyPositionAt(cell, RadiaTranslucencyOffset(cell));
            const RadiaWorldProbeCoverage coverage = RadiaWorldProbeCoverageAt(start);
            const uint noiseFrame = RadiaTranslucencyRoot.translucencyControl.y;
            const float2 noise = float2(BlueNoiseScalar(radiaProbeNoise, texel, noiseFrame),
                                        BlueNoiseScalar(radiaProbeNoise, texel + uint2(64u, 64u), noiseFrame));
            const uint side = RadiaTranslucencyRoot.translucencyGrid.w;
            const float share = 1.0 / float(side * side);
            [loop]
            for (uint index = 0u; index < side * side; ++index) {
                const float2 at = float2(float(index % side), float(index / side)) + noise;
                const float3 direction = DecodeEqualAreaOctahedral(at / float(side));
                float3 radiance = TraceRadiaTranslucencyRay(start, direction, coverage);
                const float brightest = max(radiance.r, max(radiance.g, radiance.b)) * preExposure;
                radiance *= min(1.0, RadiaTranslucencyRoot.translucencyTrace.y / max(brightest, 1.0e-6)) * share;
                average += radiance;
                moment += Luminance(radiance) * direction;
            }
        }

        StoreRadiaTranslucency(cell, average, moment, visible ? 1.0 : 0.0);
    }
}
