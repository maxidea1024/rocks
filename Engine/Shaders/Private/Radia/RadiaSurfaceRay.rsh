// 광선 하나를 광선 추적 장면(TLAS)에 쏘고 맞은 표면의 빛을 surface cache에서 읽는다(Docs/Design/RayScene 5.2절, UE
// LumenHardwareRayTracingCommon.ush TraceSurfaceCacheRay). Radia의 모든 기능이 함께 쓴다. root 상수를 읽지 않으므로 값은 부르는
// 쪽이 채운다.
//
// include하기 전에 RadiaObjectSampling.rsh와 RayTracing/RaySceneCommon.rsh의 자원을 선언해야 한다.
//
// 사용 예:
//   RadiaSurfaceRay ray;
//   ray.start = start;
//   ray.direction = direction;
//   ray.begin = bias;
//   ray.ending = RadiaRayEnd(start, direction, maxDistance, sceneRadius);
//   ... // minLitDistance, mask, rayFlags, leavesSurface, cardOffset, atlasSize, finest
//   const RadiaSurfaceRayHit hit = TraceRadiaSurfaceRay(ray);
//   if (hit.found) { radiance = RadiaSurfaceValue(hit.sum) * hit.strength; }
#pragma once

#include "/Engine/Private/Radia/RadiaObjectSampling.rsh"
#include "/Engine/Private/RayTracing/RaySceneCommon.rsh"

// 카드에 저장한 깊이와 맞은 자리가 이만큼(cm) 떨어져도 같은 표면으로 본다(UE r.Lumen.HardwareRayTracing.
// SurfaceCacheSampling.DepthBias).
static const float RadiaRayHitBias = 10.0;
// 양면 구획은 이 거리(cm) 안의 히트를, 한 면만 있는 구획은 이 거리 안의 뒷면 히트를 자기 표면으로 보고 건너뛴다(UE
// r.Lumen.HardwareRayTracing.SkipTwoSidedHitDistance·SkipBackFaceHitDistance).
static const float RadiaRaySkipTwoSided = 1.0;
static const float RadiaRaySkipBackFace = 5.0;
static const float RadiaRaySkipStep = 0.01;

struct RadiaSurfaceRay {
    // 추적하는 view의 카메라에 상대적인 world(cm)와 단위 벡터다.
    float3 start;
    float3 direction;
    // 맞기 시작하는 거리와 끝이다. 끝이 시작보다 가까우면 쏘지 않는다.
    float begin;
    float ending;
    // 이보다 가까운(cm) 표면의 빛은 0이다. 카드의 texel이 자기를 비추는 되먹임을 막는다.
    float minLitDistance;
    // RayMask*의 조합과 RAY_FLAG_*다.
    uint mask;
    uint rayFlags;
    // 시작이 표면에 있다. 바로 앞의 자기 표면을 건너뛴다.
    bool leavesSurface;
    // 맞은 자리에서 이것을 빼면 공유 상수 View의 카메라에 상대적인 위치다. 카드는 그 카메라에 상대적이다.
    float3 cardOffset;
    // surface cache 한 변의 texel 수와, 가장 고운 페이지를 고르는가다.
    float atlasSize;
    bool finest;
};

struct RadiaSurfaceRayHit {
    bool found;
    // 맞은 자리(못 맞으면 광선의 끝)까지의 거리(cm)다.
    float distanceAlong;
    // 광선 쪽을 보는 world 법선이다.
    float3 normal;
    RadiaSurfaceSum sum;
    // 볼 수 없는 뒷면이나 너무 가까운 표면이면 0이고, 아니면 1이다.
    float strength;
    // 맞은 자리에서 이미 비춘 빛(노출을 곱한 값)이다. w가 0이면 비추지 않았으므로 sum을 쓴다(RadiaRayHitStages.rsh).
    float4 shaded;
    // GPU Scene 행과 그 local 위치다(맞았을 때만).
    uint sceneRow;
    float3 localPosition;
};

// 카메라를 가운데로 장면을 담은 구(반지름 radius)를 나가는 거리다. 시작이 밖이면 0이다(UE
// ClipAndDitherNearFieldMaxTraceDistance).
float RadiaRaySceneExit(float3 start, float3 direction, float radius) {
    const float along = dot(start, direction);
    const float inside = radius * radius - dot(start, start);
    return inside > 0.0 ? sqrt(along * along + inside) - along : 0.0;
}

float RadiaRayEnd(float3 start, float3 direction, float maxDistance, float radius) {
    return min(maxDistance, RadiaRaySceneExit(start, direction, radius));
}

// 자기 표면을 맞은 히트를 건너뛸 거리다. 음수면 건너뛰지 않는다.
float RadiaRaySkipDistance(RaySceneHit hit) {
    float skip = -1.0;
    if (hit.found) {
        if ((hit.flags & RayGeometryTwoSided) != 0u) {
            skip = hit.distanceAlong < RadiaRaySkipTwoSided ? hit.distanceAlong + RadiaRaySkipStep : -1.0;
        } else if (!hit.frontFace) {
            skip = hit.distanceAlong < RadiaRaySkipBackFace ? RadiaRaySkipBackFace : -1.0;
        }
    }

    return skip;
}

RadiaSurfaceRayHit MakeRadiaSurfaceRayMiss(float distanceAlong) {
    RadiaSurfaceRayHit result;
    result.found = false;
    result.distanceAlong = distanceAlong;
    result.normal = float3(0.0, 0.0, 1.0);
    result.sum = MakeRadiaSurfaceSum();
    result.strength = 1.0;
    result.shaded = float4(0.0, 0.0, 0.0, 0.0);
    result.sceneRow = 0u;
    result.localPosition = float3(0.0, 0.0, 0.0);
    return result;
}

// 맞은 면이 빛을 내는 쪽인가다. 한 면만 있는 구획의 뒷면은 막히기만 한다.
bool RadiaRayHitLit(RaySceneHit hit) {
    return hit.frontFace || (hit.flags & RayGeometryTwoSided) != 0u;
}

float3 RadiaRayHitNormal(RaySceneHit hit) {
    return hit.frontFace ? hit.normal : -hit.normal;
}

// 카드가 쓰는 카메라에 상대적인 맞은 자리다.
float3 RadiaRayHitPosition(RadiaSurfaceRay ray, float distanceAlong) {
    return ray.start + ray.direction * distanceAlong - ray.cardOffset;
}

// 맞은 자리(광선 쪽을 보는 법선)의 표면을 surface cache에서 읽는다.
RadiaSurfaceSum SampleRadiaRayHit(uint sceneRow, float3 position, float3 normal, float atlasSize, bool finest) {
    RadiaSurfaceSampling sampling;
    sampling.bias = RadiaRayHitBias;
    sampling.encoding = RadiaSurfaceLinear;
    sampling.finest = finest;
    sampling.atlasSize = atlasSize;
    return SampleRadiaObjects(RadiaMeshHitObjects(int(sceneRow)), position, normal, sampling);
}

// 자기 표면을 건너뛰고 처음 맞은 자리를 찾는다. 빛은 읽지 않는다.
RaySceneHit FindRadiaSurfaceHit(RadiaSurfaceRay ray) {
    RaySceneHit hit = (RaySceneHit)0;
    hit.distanceAlong = ray.ending;
    if (ray.begin < ray.ending) {
        hit = TraceRayScene(MakeRay(ray.start, ray.begin, ray.direction, ray.ending), ray.rayFlags, ray.mask);
        const float skip = ray.leavesSurface ? RadiaRaySkipDistance(hit) : -1.0;
        if (skip > 0.0) {
            hit = TraceRayScene(MakeRay(ray.start, min(skip, ray.ending), ray.direction, ray.ending),
                                ray.rayFlags, ray.mask);
        }
    }

    return hit;
}

RadiaSurfaceRayHit TraceRadiaSurfaceRay(RadiaSurfaceRay ray) {
    const RaySceneHit hit = FindRadiaSurfaceHit(ray);
    RadiaSurfaceRayHit result = MakeRadiaSurfaceRayMiss(ray.ending);
    if (hit.found) {
        result.found = true;
        result.distanceAlong = hit.distanceAlong;
        result.normal = RadiaRayHitNormal(hit);
        result.sceneRow = hit.sceneRow;
        result.localPosition = hit.localPosition;
        result.strength = RadiaRayHitLit(hit) && hit.distanceAlong >= ray.minLitDistance ? 1.0 : 0.0;
        result.sum = SampleRadiaRayHit(hit.sceneRow, RadiaRayHitPosition(ray, hit.distanceAlong), result.normal,
                                       ray.atlasSize, ray.finest);
    }

    return result;
}
