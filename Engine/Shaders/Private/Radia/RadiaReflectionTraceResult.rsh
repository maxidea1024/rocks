// 화면에서 끝나지 않은 반사 광선을 읽고, 이어 추적한 결과를 적는다(Docs/Design/Renderer 37.5o절 5.3). 거리장
// 추적(RadiaReflectionFieldTrace.rsf)과 광선 추적(RadiaReflectionRayTrace.rsf)이 함께 쓴다. 맞은 자리가 화면에 보이면 지난
// 장면 색, 아니면 surface cache의 최종 조명이다. 추적한 장면의 밖은 화면을 한 번 더 추적하고, 그래도 없으면 하늘이다.
//
// 텍스처를 열여섯 개까지만 묶을 수 있어 파란 잡음과 GBuffer B를 읽지 않는다.
//
// 사용 예:
//   RadiaReflectionTrace trace;
//   if (LoadRadiaReflectionTrace(UnwrapDispatchThreadId(groupId, groupIndex, 64u), trace)) {
//       const RadiaTraceHit hit = ...;
//       RadiaDistantTrace distant = MakeRadiaDistantTrace(trace);
//       if (RadiaReflectionContinues(hit)) { ... }    // 추적한 장면의 끝으로 옮긴다
//       StoreRadiaReflectionTrace(trace, hit, 0.0, distant);
//   }
#pragma once

#include "/Engine/Private/Lighting/ScreenRayNoise.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Private/Radia/RadiaProbeSky.rsh"
#include "/Engine/Private/Radia/RadiaReflectionMath.rsh"
#include "/Engine/Private/Radia/RadiaReflectionTrace.rsh"
#include "/Engine/Private/Radia/RadiaScreenTrace.rsh"
#include "/Engine/Private/Radia/RadiaSurfaceFeedback.rsh"
#include "/Engine/Private/Radia/RadiaTraceHit.rsh"

// 맞은 자리와 화면의 표면이 같다고 보는 깊이의 차(비율)와 법선의 cos(85°)다.
static const float RadiaReflectionSameDepth = 0.01;
static const float RadiaReflectionSameNormal = 0.0871557427;

struct RadiaReflectionTrace {
    uint2 texel;
    RadiaReflectionRay ray;
    // 화면 추적이 멈춘 거리(cm)다.
    float reached;
    // 순서 번호와, 그것으로 바뀌는 [0, 1)의 잡음이다.
    uint frame;
    float noise;
};

// 먼 화면 추적의 시작과 거리(cm)다. 거리가 0이면 하지 않는다.
struct RadiaDistantTrace {
    float3 start;
    float reach;
};

// 목록의 place번째 광선이다. 없으면 거짓이다.
bool LoadRadiaReflectionTrace(uint place, out RadiaReflectionTrace trace) {
    trace = (RadiaReflectionTrace)0;
    const bool listed = place < radiaRemainingCounts.Load(0u);
    if (listed) {
        const uint2 entry = radiaRemainingRays.Load2(place * RadiaProbeRemainingBytes);
        trace.texel = UnpackRadiaProbePair(entry.x);
        uint2 pixel = trace.texel;
        if (RadiaProbeRoot.probeGrid.z > 1u) {
            pixel = min(trace.texel * 2u + RadiaReflectionJitter(trace.texel, RadiaProbeRoot.probeTrace.w),
                        uint2(renderSize) - 1u);
        }

        trace.ray = LoadRadiaReflectionRay(trace.texel, pixel);
        trace.reached = asfloat(entry.y);
        trace.frame = RadiaProbeRoot.probeTrace.w % RadiaProbeSequence;
        trace.noise = ScreenRayInterleavedGradientNoise(float2(trace.texel) + 0.5, trace.frame);
    }

    return listed;
}

RadiaDistantTrace MakeRadiaDistantTrace(RadiaReflectionTrace trace) {
    RadiaDistantTrace distant;
    distant.start = trace.ray.position;
    distant.reach = float(RadiaProbeRoot.probeTrace.y);
    return distant;
}

// 못 맞은 광선을 추적한 장면의 끝에서 화면으로 이어 가는가다.
bool RadiaReflectionContinues(RadiaTraceHit hit) {
    return !hit.found && RadiaProbeHas(RadiaProbeFlagPreviousScene) && RadiaProbeHas(RadiaReflectionFlagDistant);
}

// 맞은 자리가 이번 화면에 보이면 지난 프레임의 장면 색을 읽는다.
bool ReadRadiaVisibleHit(float3 position, float3 normal, float noise, out float3 radiance) {
    radiance = float3(0.0, 0.0, 0.0);
    bool found = false;
    const float4 clip = mul(float4(position, 1.0), translatedWorldToClip);
    const float2 uv = RadiaScreenUv(clip);
    if (clip.w > 0.0 && all(uv >= 0.0) && all(uv < 1.0)) {
        const uint2 pixel = uint2(uv * renderSize);
        const int2 texel = int2(viewRectMin) + int2(pixel);
        const float deviceZ = sceneDepth.Load(int3(texel, 0));
        const float depth = ConvertFromDeviceZ(max(deviceZ, 1.0e-12));
        const float hitDepth = mul(float4(position, 1.0), translatedWorldToView).z;
        const float3 seen = gbufferA.Load(int3(texel, 0)).xyz * 2.0 - 1.0;
        if (deviceZ > 0.0 && abs(depth - hitDepth) < RadiaReflectionSameDepth * hitDepth &&
            dot(seen, normal) > RadiaReflectionSameNormal) {
            const float3 surface = ScreenToTranslatedWorld(float2(texel) + 0.5, deviceZ);
            const RadiaReprojection past = ReprojectRadiaSurface(float2(pixel), surface, depth);
            found = ReadRadiaPreviousScene(float2(pixel) + 0.5, past, noise, radiance);
        }
    }

    return found;
}

// 추적한 장면이 끝난 곳부터 화면을 다시 추적한다.
bool TraceRadiaDistantScreen(RadiaReflectionRay ray, RadiaDistantTrace distant, float noise, out float distanceAlong,
                             out float3 radiance) {
    radiance = float3(0.0, 0.0, 0.0);
    distanceAlong = 0.0;
    bool found = false;
    if (distant.reach > 0.0) {
        const RadiaScreenTrace trace = TraceRadiaScreen(distant.start, ray.direction, distant.reach);
        if (trace.found) {
            const float3 position = ScreenToTranslatedWorld(viewRectMin + trace.pixel, trace.deviceZ);
            const RadiaReprojection past =
                ReprojectRadiaSurface(trace.pixel, position, ConvertFromDeviceZ(trace.deviceZ));
            found = ReadRadiaPreviousScene(trace.pixel, past, noise, radiance);
            distanceAlong = length(distant.start - ray.position) + trace.distanceAlong;
        }
    }

    return found;
}

// 픽셀 하나와 원뿔이 맞은 자리에서 덮는 반지름(cm)이다.
float RadiaReflectionConeRadius(RadiaReflectionRay ray, float distanceAlong) {
    const float pixelAngle = 1.0 / (viewToClip[0][0] * renderSize.x);
    return (ray.depth + distanceAlong) * pixelAngle + distanceAlong * tan(min(ray.coneAngle, 1.0));
}

// 되먹임은 홀수 프레임에만 적는다. 짝수 프레임은 화면 probe의 것이다.
void WriteRadiaReflectionFeedback(RadiaReflectionRay ray, RadiaTraceHit hit) {
    const uint4 control = RadiaTraceFeedbackControl();
    if ((RadiaProbeRoot.probeTrace.w & 1u) != 0u && control.x != 0u) {
        const uint factor = max(RadiaProbeRoot.probeGrid.z, 1u);
        const uint2 inTile = (ray.pixel & (control.x - 1u)) / factor;
        if (all(inTile == control.yz / factor)) {
            const float radius = RadiaReflectionConeRadius(ray, hit.distanceAlong);
            WriteRadiaFeedback(ray.pixel, control, hit.sum, radius, RadiaProbeRoot.probeScale.x);
        }
    }
}

// traced의 거리는 반사면에서 광선을 따라 offset(cm)만큼 띄운 자리부터 잰 것이다.
void StoreRadiaReflectionTrace(RadiaReflectionTrace trace, RadiaTraceHit traced, float offset,
                               RadiaDistantTrace distant) {
    const RadiaReflectionRay ray = trace.ray;
    RadiaProbeHit hit;
    hit.found = traced.found;
    hit.moving = false;
    hit.distanceAlong = traced.distanceAlong + offset;
    float3 radiance = float3(0.0, 0.0, 0.0);
    if (traced.found) {
        const float3 position = ray.position + ray.direction * hit.distanceAlong;
        bool visible = false;
        if (RadiaProbeHas(RadiaProbeFlagPreviousScene) && RadiaProbeHas(RadiaReflectionFlagHitColor)) {
            visible = ReadRadiaVisibleHit(position, traced.normal, trace.noise, radiance);
        }

        if (!visible) {
            radiance = RadiaTraceRadiance(traced);
            WriteRadiaReflectionFeedback(ray, traced);
        }
    } else if (RadiaReflectionContinues(traced)) {
        float distanceAlong;
        hit.found = TraceRadiaDistantScreen(ray, distant, trace.noise, distanceAlong, radiance);
        hit.distanceAlong = hit.found ? distanceAlong : hit.distanceAlong;
    }

    if (hit.found) {
        radiance += RadiaProbeSkyLeak(ray.direction, hit.distanceAlong);
    } else {
        radiance = RadiaProbeSky(ray.direction, 0.0);
    }

    radiaProbeRadianceTarget[trace.texel] = float4(LimitRadiaReflection(radiance), 0.0);
    radiaProbeHitsTarget[trace.texel] = PackRadiaProbeHit(hit);
}
