// 광선을 광선 추적 장면(TLAS)에 쏘고 맞은 표면의 빛을 surface cache에서 읽는다(Docs/Design/RayScene 5.2절, UE
// LumenHardwareRayTracingCommon.ush TraceSurfaceCacheRay). RadiaFieldTrace.rsh의 TraceRadiaFields를 대신한다. 화면 probe와
// 반사가 함께 쓴다.
//
// include하는 .rsf가 맨 앞에서 RADIA_RAY_TRACE를 1로 정의해야 한다. 그러면 RadiaProbeCommon.rsh가 거리장 대신 광선 추적
// 장면을 묶은 파라미터(RadiaRayTraceParameters)를 쓴다.
//
// root 상수 RadiaProbeRoot는 거리장 추적과 같고 아래만 다르다: probeField.x = 광선 시작의 치우침(cm), probeField.y = 장면을
// 담은 구의 반지름(cm — 카메라가 중심), probeScale.w = 화면 추적이 멈춘 자리에서 물러나는 거리(cm), probeFeedback.w의 위 16 bit =
// 시작을 법선 쪽으로 띄우는 거리(half, cm).
//
// 사용 예:
//   RadiaRay ray;
//   ... // start, direction, reached, maxDistance, minLitDistance, mask
//   const RadiaRayHit hit = TraceRadiaRays(ray);
//   if (hit.surface.found) { radiance = RadiaTraceRadiance(hit.surface); }
#pragma once

#if !defined(RADIA_RAY_TRACE)
#error "RadiaRayTrace.rsh needs RADIA_RAY_TRACE 1 before the first include"
#endif

#include "/Engine/Private/Radia/RadiaTraceHit.rsh"
#include "/Engine/Private/RayTracing/RaySceneCommon.rsh"

// 카드에 저장한 깊이와 맞은 자리가 이만큼(cm) 떨어져도 같은 표면으로 본다(UE r.Lumen.HardwareRayTracing.
// SurfaceCacheSampling.DepthBias).
static const float RadiaRayHitBias = 10.0;
// 양면 구획은 이 거리(cm) 안의 히트를, 한 면만 있는 구획은 이 거리 안의 뒷면 히트를 자기 표면으로 보고 건너뛴다(UE
// r.Lumen.HardwareRayTracing.SkipTwoSidedHitDistance·SkipBackFaceHitDistance).
static const float RadiaRaySkipTwoSided = 1.0;
static const float RadiaRaySkipBackFace = 5.0;
static const float RadiaRaySkipStep = 0.01;

struct RadiaRay {
    // 카메라에 상대적인 world(cm)와 단위 벡터다.
    float3 start;
    float3 direction;
    // 앞선 추적이 멈춘 거리와 끝이다.
    float reached;
    float maxDistance;
    // 이보다 가까운(cm) 표면의 빛은 0이다. 카드의 texel이 자기를 비추는 되먹임을 막는다.
    float minLitDistance;
    // RayMask*의 조합이다.
    uint mask;
};

struct RadiaRayHit {
    RadiaTraceHit surface;
    // GPU Scene 행과 그 local 위치다(맞았을 때만).
    uint sceneRow;
    float3 localPosition;
};

float RadiaRayNormalBias() {
    return f16tof32(RadiaProbeRoot.probeFeedback.w >> 16u);
}

// 장면을 담은 구를 나가는 거리다. 시작이 밖이면 0이다(UE ClipAndDitherNearFieldMaxTraceDistance).
float RadiaRaySceneExit(float3 start, float3 direction) {
    const float radius = RadiaProbeRoot.probeField.y;
    const float along = dot(start, direction);
    const float inside = radius * radius - dot(start, start);
    return inside > 0.0 ? sqrt(along * along + inside) - along : 0.0;
}

// 시작을 구의 끝으로 옮긴다: 그 밖을 화면 추적으로 이어 갈 때 쓴다. 이음새가 줄도록 끝보다 조금 안에서 시작한다(식은
// StartRayOutsideGlobalDistanceField와 같다). steps는 이어 가는 추적의 걸음 수다.
void StartRadiaRayOutsideScene(inout float3 start, float3 direction, inout float reach, uint steps) {
    const float leaving = RadiaRaySceneExit(start, direction);
    if (leaving > 0.0) {
        const float pull = 1.0 / (2.0 * float(steps) - 1.0);
        const float skipped = max(leaving + (leaving - reach) * pull, 0.0);
        start += direction * skipped;
        reach = max(reach - skipped, 0.0);
    }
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

RadiaRayHit TraceRadiaRays(RadiaRay ray) {
    RadiaRayHit result;
    result.surface = MakeRadiaTraceMiss(ray.maxDistance);
    result.sceneRow = 0u;
    result.localPosition = float3(0.0, 0.0, 0.0);
    const float bias = RadiaProbeRoot.probeField.x;
    const float ending = min(ray.maxDistance, RadiaRaySceneExit(ray.start, ray.direction));
    const float reached = max(ray.reached, bias);
    if (reached < ending) {
        // 화면 추적은 표면의 뒤로 조금 들어가 멈출 수 있다.
        const float begin = max(reached - RadiaProbeRoot.probeScale.w, bias);
        RaySceneHit hit =
            TraceRayScene(MakeRay(ray.start, begin, ray.direction, ending), RAY_FLAG_NONE, ray.mask);
        const float skip = RadiaRaySkipDistance(hit);
        if (skip > 0.0) {
            hit = TraceRayScene(MakeRay(ray.start, min(skip, ending), ray.direction, ending), RAY_FLAG_NONE,
                                ray.mask);
        }

        if (hit.found) {
            result.sceneRow = hit.sceneRow;
            result.localPosition = hit.localPosition;
            result.surface.found = true;
            result.surface.distanceAlong = hit.distanceAlong;
            result.surface.normal = hit.frontFace ? hit.normal : -hit.normal;
            // 한 면만 있는 구획의 뒷면은 막히기만 한다.
            const bool visible = hit.frontFace || (hit.flags & RayGeometryTwoSided) != 0u;
            result.surface.strength = visible && hit.distanceAlong >= ray.minLitDistance ? 1.0 : 0.0;
            RadiaSurfaceSampling sampling;
            sampling.bias = RadiaRayHitBias;
            sampling.encoding = RadiaSurfaceLinear;
            sampling.finest = true;
            sampling.atlasSize = float(RadiaProbeRoot.probeControl.w);
            result.surface.sum =
                SampleRadiaObjects(RadiaMeshHitObjects(int(hit.sceneRow)),
                                   ray.start + ray.direction * hit.distanceAlong, result.surface.normal, sampling);
        }
    }

    return result;
}
