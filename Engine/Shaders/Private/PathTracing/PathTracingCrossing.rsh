// 경로가 히트까지의 볼륨을 걷는다(Docs/Design/RayScene 13.2절). 추적하는 CS(PathTracingTrace.rsf)와, 구름을 보는 경로를 대신 걷는
// 구름 머티리얼의 CS(PathTracingCloud.rsf)가 같이 쓴다.
//
// include하기 전에 PathTracingRoot, pathTracingVolumes와 쓰기 버퍼 rayPathsOutput, pathTracingLightsOutput을 선언해야 한다.
//
// 사용 예:
//   CrossPathVolumes(slot, path, false, record, place);       // 경로를 저장하고, 산란하면 기록을 그 자리로 옮긴다
//   light += path.weight * PathSunDiscs(path);                // 아무것도 맞지 않은 곧은 경로
#pragma once

#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"
#include "/Engine/Private/PathTracing/PathTracingGuides.rsh"
#include "/Engine/Private/PathTracing/PathTracingHoldout.rsh"
#include "/Engine/Private/PathTracing/PathTracingSegment.rsh"
#include "/Engine/Private/PathTracing/PathTracingVolumes.rsh"
#include "/Engine/Private/RayTracing/RayHitPlace.rsh"
#include "/Engine/Private/RayTracing/RayHitRecord.rsh"
#include "/Engine/Private/RayTracing/RayPath.rsh"

// 물체에 닿지 않은 자리의 기록이다. 매질에서 산란했거나 땅에 닿았다.
void MoveHitAlong(RayPath path, float along, inout RayHitRecord record, inout RayHitPlace place) {
    record.found = false;
    record.distanceAlong = along;
    record.coneWidth = path.width + path.spread * along;
    place = NoRayHitPlace();
    place.position = path.start + path.direction * along;
}

// 볼륨을 적분할 끝이다. 볼륨에서 산란한 빛만 땅을 본다. 카메라에서 보이게 하는 설정이 따로 있다(13.4절).
float PathVolumeReach(RayPath path, PathVolumeRay ray, float distanceAlong) {
    const bool seesGround = path.scatter == RayPathScatterVolume || PathTracingHas(PathTracingShowsGround);
    return seesGround ? min(distanceAlong, PathVolumeGround(ray)) : distanceAlong;
}

// 국소 광원을 고를 구간이다(13.10절). 산란할 수 없거나, 산란한 빛을 더하지 않는 경로에는 구간이 없다.
PathSegment PathSegmentOf(RayPath path, bool seesClouds, float distanceAlong) {
    PathSegment segment = NoPathSegment();
    const bool counts = path.scatter != RayPathScatterNone || PathTracingHas(PathTracingPartVolume);
    if (counts && MayPathScatter(path)) {
        const PathVolumeRay ray = MakePathVolumeRay(path.start, path.direction);
        segment.weight = path.weight;
        segment.reach = min(PathVolumeReach(path, ray, distanceAlong),
                            PathSegmentEnd(path.start, path.direction, seesClouds));
    }

    return segment;
}

// 히트까지의 볼륨을 걷는다. 경로의 무게를 바꾸고, 볼륨에서 산란하거나 땅에 먼저 닿으면 기록을 그 자리로 옮긴다.
void CrossPathVolumes(uint slot, inout RayPath path, bool seesClouds, inout RayHitRecord record,
                      inout RayHitPlace place) {
    PathVolumeRay ray = MakePathVolumeRay(path.start, path.direction);
    ray.holds = PathHeldVolumes(path.straight);
    const float ground = PathVolumeGround(ray);
    const float reach = PathVolumeReach(path, ray, record.distanceAlong);
    const uint4 seed = PathVolumeSeed(slot, PathVolumeAlongRay);
    const bool scatters = MayPathScatter(path);
    // 산란할 수 없는 경로도 격자를 지나면 걷는다. 지난 비율에 식이 없고 발광을 더해야 한다. 산란하는 볼륨과 섞인
    // holdout의 몫도 걸어야 안다.
    const bool analytic = PathTracingHas(PathTracingAnalyticTransmittance) && !MustWalkPathVolumes(ray, reach);
    const bool holds = OnlyHoldsPathVolumes(ray, reach);
    PathVolumeWalk walk = (PathVolumeWalk)0;
    if (!analytic || (!holds && (scatters || ray.holds != 0u))) {
        walk = WalkPathVolumes(ray, reach, path.weight, scatters, seed);
        AddPathVolumeGuide(pathTracingLightsOutput, slot, path.weight * walk.gathered, path.roughness);
    }

    const float3 passed = analytic ? exp(-PathVolumeDepth(ray, reach)) : walk.passed;
    AddPathHoldout(pathTracingLightsOutput, slot, path.weight * (holds ? 1.0 - passed : walk.held));
    const PathVolumeTurn turn =
        ChoosePathVolumeTurn(walk, path.weight, passed, PathTracingRandom(slot, PathRandomMedium).x);
    if (turn.scattered) {
        MoveHitAlong(path, walk.distanceAlong, record, place);
        record.medium = true;
        record.segment = PathTracingHas(PathTracingSegments) &&
                         walk.distanceAlong < PathSegmentEnd(path.start, path.direction, seesClouds);
        StorePathPhase(rayPathsOutput, PathMediumAddress(slot), walk.phase);
    }

    if (any(walk.emitted > 0.0)) {
        const float3 emitted = path.weight * walk.emitted;
        const uint address = slot * PathTracingLightBytes;
        const float3 light = asfloat(pathTracingLightsOutput.Load3(address));
        pathTracingLightsOutput.Store3(address,
                                       asuint(light + (path.straight ? emitted : LimitPathLight(emitted))));
    }

    if (!turn.scattered && ground <= reach) {
        MoveHitAlong(path, ground, record, place);
        record.ground = true;
        place.normal = normalize(ray.airRay.origin + path.direction * (ground / PathKilometer));
        place.lit = true;
        place.holdout = (ray.holds & PathTracingHoldsAtmosphere) != 0u;
    }

    path.weight *= turn.weight;
    StoreRayPath(rayPathsOutput, slot, path);
}

// 카메라에서 곧게 온 광선이 보는 대기 광원의 원반이다(노출을 곱하지 않은 밝기). 대기가 holdout이면 보이지 않는다.
float3 PathSunDiscs(RayPath path) {
    float3 light = float3(0.0, 0.0, 0.0);
    const PathVolumeRay ray = MakePathVolumeRay(path.start, path.direction);
    if (PathVolumeGround(ray) >= PathNoDistance && !PathTracingHas(PathTracingHoldsAtmosphere)) {
        [unroll]
        for (uint index = 0u; index < PathVolumeDiscs; ++index) {
            const uint address = (PathVolumeDiscRow + index * 2u) * 16u;
            const float4 cone = asfloat(pathTracingVolumes.Load4(address));
            const float3 luminance = asfloat(pathTracingVolumes.Load3(address + 16u));
            light += dot(path.direction, cone.xyz) > cone.w ? luminance : float3(0.0, 0.0, 0.0);
        }
    }

    return light;
}
