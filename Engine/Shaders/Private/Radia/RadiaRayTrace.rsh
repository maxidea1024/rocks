// 화면 probe와 반사의 광선을 광선 추적 장면에 쏜다(Docs/Design/RayScene 5.2절). RadiaFieldTrace.rsh의 TraceRadiaFields를
// 대신한다.
//
// root 상수 RadiaProbeRoot는 거리장 추적과 같고 아래만 다르다: probeField.x = 광선이 맞기 시작하는 거리(cm), probeField.y =
// 장면을 담은 구의 반지름(cm — 카메라가 중심), probeScale.w = 화면 추적이 멈춘 자리에서 물러나는 거리(cm), probeFeedback.w의 위
// 16 bit = 시작을 법선 쪽으로 띄우는 거리(half, cm).
//
// 사용 예:
//   RadiaRay ray;
//   ... // start, direction, reached, maxDistance, minLitDistance, mask
//   const RadiaRayHit hit = TraceRadiaRays(ray);
//   if (hit.surface.found) { radiance = RadiaTraceRadiance(hit.surface); }
#pragma once

#include "/Engine/Private/Radia/RadiaTraceHit.rsh"
#include "/Engine/Private/Radia/RadiaSurfaceRay.rsh"

struct RadiaRay {
    // 카메라에 상대적인 world(cm)와 단위 벡터다.
    float3 start;
    float3 direction;
    // 앞선 추적이 멈춘 거리와 끝이다.
    float reached;
    float maxDistance;
    // 이보다 가까운(cm) 표면의 빛은 0이다.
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

// 시작을 구의 끝으로 옮긴다: 그 밖을 화면 추적으로 이어 갈 때 쓴다. 이음새가 줄도록 끝보다 조금 안에서 시작한다(식은
// StartRayOutsideGlobalDistanceField와 같다). steps는 이어 가는 추적의 걸음 수다.
void StartRadiaRayOutsideScene(inout float3 start, float3 direction, inout float reach, uint steps) {
    const float leaving = RadiaRaySceneExit(start, direction, RadiaProbeRoot.probeField.y);
    if (leaving > 0.0) {
        const float pull = 1.0 / (2.0 * float(steps) - 1.0);
        const float skipped = max(leaving + (leaving - reach) * pull, 0.0);
        start += direction * skipped;
        reach = max(reach - skipped, 0.0);
    }
}

RadiaRayHit TraceRadiaRays(RadiaRay ray) {
    const float bias = RadiaProbeRoot.probeField.x;
    const float ending = RadiaRayEnd(ray.start, ray.direction, ray.maxDistance, RadiaProbeRoot.probeField.y);
    const float reached = max(ray.reached, bias);
    RadiaSurfaceRay path;
    path.start = ray.start;
    path.direction = ray.direction;
    // 화면 추적은 표면의 뒤로 조금 들어가 멈출 수 있다. 끝까지 간 광선은 다시 쏘지 않는다.
    path.begin = reached < ending ? max(reached - RadiaProbeRoot.probeScale.w, bias) : ending;
    path.ending = ending;
    path.minLitDistance = ray.minLitDistance;
    path.mask = ray.mask;
    path.rayFlags = RAY_FLAG_NONE;
    path.leavesSurface = true;
    path.cardOffset = float3(0.0, 0.0, 0.0);
    path.atlasSize = float(RadiaProbeRoot.probeControl.w);
    path.finest = true;
    const RadiaSurfaceRayHit hit = TraceRadiaSurfaceRay(path);
    RadiaRayHit result;
    result.surface.found = hit.found;
    result.surface.distanceAlong = hit.found ? hit.distanceAlong : ray.maxDistance;
    result.surface.normal = hit.normal;
    result.surface.sum = hit.sum;
    result.surface.strength = hit.strength;
    result.sceneRow = hit.sceneRow;
    result.localPosition = hit.localPosition;
    return result;
}
