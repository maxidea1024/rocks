// Radia world probe의 빛을 읽는다(Docs/Design/Renderer 37.5n절 6, UE LumenRadianceCacheInterpolation.ush). 위치는 카메라에
// 상대적인 world(cm)다.
//
// include하기 전에 아래를 선언해야 한다(빛의 짝 샘플러는 bilinear clamp):
//   Buffer<float4> radiaWorldProbeTable;
//   ByteAddressBuffer radiaWorldProbeCells;
//   Texture2D<float4> radiaWorldProbeRadiance;
//   Texture2D<float> radiaWorldProbeHitDistance;
// 빛을 다른 텍스처에 옮겨 담은 쪽은 아래 둘을 먼저 정의한다. 거리가 없으면 distanceAlong은 0이다.
//   RADIA_WORLD_PROBE_RADIANCE_AT(texel, invSize) — 빛 atlas의 자리 texel(테두리 포함)을 bilinear로 읽은 rgb
//   RADIA_WORLD_PROBE_HIT_DISTANCE 0
//
// 사용 예:
//   const RadiaWorldProbeCoverage coverage = RadiaWorldProbeCoverageAt(position);
//   if (coverage.covered) {
//       // coverage.shortDistance까지는 직접 추적하고, 그 뒤만 읽는다.
//       const RadiaWorldProbeSample light = SampleRadiaWorldProbes(coverage, position, direction);
//   }
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/Radia/RadiaWorldProbePlacement.rsh"
#include "/Engine/Private/Radia/RadiaWorldProbeRays.rsh"

#ifndef RADIA_WORLD_PROBE_RADIANCE_AT
#define RADIA_WORLD_PROBE_RADIANCE_AT(texel, invSize)                                                                  \
    radiaWorldProbeRadiance.SampleLevel(radiaWorldProbeRadianceSampler, (texel) * (invSize), 0.0).rgb
#endif
#ifndef RADIA_WORLD_PROBE_HIT_DISTANCE
#define RADIA_WORLD_PROBE_HIT_DISTANCE 1
#endif

struct RadiaWorldProbeCoverage {
    // 여덟 probe를 모두 읽을 수 있다.
    bool covered;
    RadiaWorldProbeSpot spot;
    // 이 거리(cm)까지는 world probe가 보지 못한다.
    float shortDistance;
    // 여덟 probe의 번호다.
    uint4 lower;
    uint4 upper;
};

RadiaWorldProbeCoverage RadiaWorldProbeCoverageAt(float3 position) {
    RadiaWorldProbeCoverage coverage;
    coverage.spot = FindRadiaWorldProbeSpot(position);
    coverage.covered = coverage.spot.inside;
    coverage.shortDistance = 0.0;
    coverage.lower = uint4(0u, 0u, 0u, 0u);
    coverage.upper = uint4(0u, 0u, 0u, 0u);
    if (coverage.covered) {
        // 가장 먼 모서리의 probe까지의 거리와, 그 probe의 광선이 시작하는 거리의 합이다.
        coverage.shortDistance = 2.0 * LoadRadiaWorldProbeClipmap(coverage.spot.clipmap).startDistance;
        const uint grid = uint(radiaWorldProbeTable.Load(int(RadiaWorldProbeTableCounts)).y);
        [unroll]
        for (uint corner = 0u; corner < 4u; ++corner) {
            const uint lower = RadiaWorldProbeCellNumber(RadiaWorldProbeCornerCell(coverage.spot, corner), grid);
            const uint upper = RadiaWorldProbeCellNumber(RadiaWorldProbeCornerCell(coverage.spot, corner + 4u), grid);
            coverage.lower[corner] = radiaWorldProbeCells.Load(lower * 4u);
            coverage.upper[corner] = radiaWorldProbeCells.Load(upper * 4u);
        }

        coverage.covered = all((coverage.lower & RadiaWorldProbeUnreadable) == 0u) &&
                           all((coverage.upper & RadiaWorldProbeUnreadable) == 0u);
    }

    return coverage;
}

struct RadiaWorldProbeSample {
    // 노출을 곱하지 않은 밝기다. 하늘까지 담고 있다.
    float3 radiance;
    // probe에서 맞은 거리(cm)의 평균이다. 모두 빗나가면 RadiaWorldProbeMissDistance다.
    float distanceAlong;
};

RadiaWorldProbeSample SampleRadiaWorldProbes(RadiaWorldProbeCoverage coverage, float3 position, float3 direction) {
    const float4 counts = radiaWorldProbeTable.Load(int(RadiaWorldProbeTableCounts));
    const float4 reading = radiaWorldProbeTable.Load(int(RadiaWorldProbeTableReading));
    const uint probesPerRow = uint(counts.z);
    const uint rays = uint(counts.w);
    const RadiaWorldProbeClipmap placed = LoadRadiaWorldProbeClipmap(coverage.spot.clipmap);
    RadiaWorldProbeSample light;
    light.radiance = float3(0.0, 0.0, 0.0);
    light.distanceAlong = 0.0;
    [loop]
    for (uint corner = 0u; corner < 8u; ++corner) {
        const uint probe = corner < 4u ? coverage.lower[corner & 3u] : coverage.upper[corner & 3u];
        const RadiaWorldProbeCell place = RadiaWorldProbeCornerCell(coverage.spot, corner);
        const RadiaWorldProbeRay ray = ReprojectRadiaWorldProbe(
            position - RadiaWorldProbePosition(placed, place.cell), direction, reading.x * placed.startDistance);
        const float2 at = EncodeEqualAreaOctahedral(ray.direction) * counts.w;
        const uint2 slot = uint2(probe % probesPerRow, probe / probesPerRow);
        // 빛의 atlas에는 테두리가 한 texel씩 있다.
        const float2 bordered = float2(slot * (rays + 2u)) + 1.0 + at;
        const float3 share =
            lerp(1.0 - coverage.spot.between, coverage.spot.between, float3(place.cell - coverage.spot.first));
        const float weight = share.x * share.y * share.z;
        light.radiance += RADIA_WORLD_PROBE_RADIANCE_AT(bordered, reading.z) * (ray.scale * weight);
#if RADIA_WORLD_PROBE_HIT_DISTANCE
        const uint2 texel = slot * rays + min(uint2(at), rays - 1u);
        light.distanceAlong += radiaWorldProbeHitDistance.Load(int3(int2(texel), 0)) * weight;
#endif
    }

    light.radiance *= reading.y;
    return light;
}
