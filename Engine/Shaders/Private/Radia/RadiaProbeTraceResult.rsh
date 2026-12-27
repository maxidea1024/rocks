// 화면에서 끝나지 않은 probe 광선을 읽고, 이어 추적한 결과를 적는다(Docs/Design/Renderer 37.5m절 4·37.5n절 6).
// 거리장 추적(RadiaProbeFieldTrace.rsf)과 광선 추적(RadiaProbeRayTrace.rsf)이 함께 쓴다.
//
// 사용 예:
//   RadiaProbeTrace trace;
//   if (LoadRadiaProbeTrace(UnwrapDispatchThreadId(groupId, groupIndex, 64u), trace)) {
//       const RadiaTraceHit hit = ...;    // trace.reached부터 trace.maxDistance까지
//       StoreRadiaProbeTrace(trace, hit, false);
//   }
#pragma once

#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Private/Radia/RadiaProbeSky.rsh"
#include "/Engine/Private/Radia/RadiaTraceHit.rsh"
#include "/Engine/Private/Radia/RadiaSurfaceFeedback.rsh"
#include "/Engine/Private/Radia/RadiaWorldProbeSampling.rsh"

struct RadiaProbeTrace {
    // 광선의 칸과, probe의 atlas 자리다.
    uint2 texel;
    uint2 probeAtlas;
    // probe의 자리(카메라에 상대적인 world, cm)와 view 깊이(cm), 법선이다.
    float3 position;
    float depth;
    float3 facing;
    float3 direction;
    uint level;
    // 화면 추적이 멈춘 거리와, 이어 갈 가장 먼 거리(cm)다.
    float reached;
    float maxDistance;
    RadiaWorldProbeCoverage coverage;
};

// 목록의 place번째 광선이다. 없으면 거짓이다.
bool LoadRadiaProbeTrace(uint place, out RadiaProbeTrace trace) {
    trace = (RadiaProbeTrace)0;
    const bool listed = place < radiaRemainingCounts.Load(0u);
    if (listed) {
        const uint2 entry = radiaRemainingRays.Load2(place * RadiaProbeRemainingBytes);
        trace.texel = UnpackRadiaProbePair(entry.x);
        trace.probeAtlas = trace.texel / RadiaProbeRoot.probeTrace.x;
        const float4 probe = radiaProbePosition.Load(int3(int2(trace.probeAtlas), 0));
        trace.position = probe.xyz;
        trace.depth = probe.w;
        trace.facing = DecodeRadiaProbeNormal(radiaProbeNormal.Load(int3(int2(trace.probeAtlas), 0))).normal;
        const RadiaProbeRay chosen = UnpackRadiaProbeRay(radiaProbeRayInfo.Load(int3(int2(trace.texel), 0)));
        trace.direction = RadiaProbeRayDirection(chosen, RadiaProbeRayOffset(trace.probeAtlas));
        trace.level = chosen.level;
        trace.reached = asfloat(entry.y);
        trace.coverage = RadiaWorldProbeCoverageAt(probe.xyz);
        trace.maxDistance = trace.coverage.covered
                                ? min(RadiaProbeRoot.probeScreen.z, trace.coverage.shortDistance)
                                : RadiaProbeRoot.probeScreen.z;
    }

    return listed;
}

// 이 광선이 되먹임을 적는 픽셀인가다. 타일마다 probe 하나가 광선 하나를 적는다.
bool RadiaProbeWritesFeedback(uint2 texel, out uint2 pixel) {
    const uint2 scaled = texel * RadiaProbeRoot.probeGrid.w;
    const uint side = RadiaProbeRoot.probeTrace.x;
    pixel = scaled / side;
    const uint4 control = RadiaTraceFeedbackControl();
    const uint tile = control.x;
    bool writes = false;
    if (tile != 0u && all(scaled % side < RadiaProbeRoot.probeGrid.ww) && all(pixel < uint2(renderSize))) {
        // 광선 하나가 덮는 픽셀에 이번 자리가 들어 있어야 한다.
        const uint covered = max(RadiaProbeRoot.probeGrid.w / side, 1u);
        const uint2 inTile = pixel & (tile - 1u);
        const uint2 target = control.yz;
        writes = all(target >= inTile) && all(target < inTile + covered);
        pixel = pixel - inTile + target;
    }

    return writes;
}

// 맞으면 surface cache의 빛, 빗나가면 world probe나 하늘이다. moving은 맞은 표면이 probe에서 볼 때 움직이는가다.
void StoreRadiaProbeTrace(RadiaProbeTrace trace, RadiaTraceHit traced, bool moving) {
    RadiaProbeHit hit;
    hit.found = traced.found;
    hit.moving = moving;
    hit.distanceAlong = traced.distanceAlong;
    float3 radiance = float3(0.0, 0.0, 0.0);
    if (hit.found) {
        radiance = RadiaTraceRadiance(traced) + RadiaProbeSkyLeak(trace.direction, hit.distanceAlong);
        uint2 feedbackPixel;
        if (RadiaProbeWritesFeedback(trace.texel, feedbackPixel)) {
            // 칸 하나의 원뿔이 맞은 자리에서 덮는 반지름이다.
            const float cells = float(RadiaProbeRoot.probeTrace.x << trace.level);
            const float radius = hit.distanceAlong * (2.0 / cells);
            WriteRadiaFeedback(feedbackPixel, RadiaTraceFeedbackControl(), traced.sum, radius,
                               RadiaProbeRoot.probeScale.x);
        }
    } else if (trace.coverage.covered) {
        const RadiaWorldProbeSample light = SampleRadiaWorldProbes(trace.coverage, trace.position, trace.direction);
        hit.distanceAlong = min(light.distanceAlong, RadiaProbeRoot.probeScreen.z);
        radiance = light.radiance * preExposure;
        if (light.distanceAlong <= RadiaWorldProbeMaxHitDistance) {
            radiance += RadiaProbeSkyLeak(trace.direction, light.distanceAlong);
        }
    } else {
        radiance = RadiaProbeSky(trace.direction, 0.0);
    }

    radiaProbeRadianceTarget[trace.texel] = float4(radiance, 0.0);
    radiaProbeHitsTarget[trace.texel] = PackRadiaProbeHit(hit);
}
