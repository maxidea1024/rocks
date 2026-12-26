// 거리장이나 광선 추적이 맞힌 표면과 거기서 나가는 빛이다(Docs/Design/Renderer 37.5m절 4, Docs/Design/RayScene 5.2절).
// 화면 probe와 반사가 함께 쓴다. 읽는 자원의 이름은 RadiaProbeCommon.rsh의 파라미터에 있다.
//
// 사용 예:
//   const RadiaTraceHit hit = TraceRadiaFields(ray);
//   if (hit.found) {
//       radiance = RadiaTraceRadiance(hit) + RadiaProbeSkyLeak(ray.direction, hit.distanceAlong);
//   }
#pragma once

// 파라미터가 있는 파일이 앞이다.
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

#include "/Engine/Private/Radia/RadiaObjectSampling.rsh"

struct RadiaTraceHit {
    bool found;
    // 광선의 시작에서 맞은 자리(못 맞으면 추적의 끝)까지의 거리(cm)다.
    float distanceAlong;
    // 광선 쪽을 보는 world 법선이다.
    float3 normal;
    RadiaSurfaceSum sum;
    // 시작 가까이에서 자기 표면을 맞은 빛이나 볼 수 없는 뒷면의 빛을 지우는 비율이다.
    float strength;
    // 맞은 자리에서 이미 비춘 빛(노출을 곱한 값)이다. w가 0이면 sum을 쓴다.
    float4 shaded;
};

RadiaTraceHit MakeRadiaTraceMiss(float distanceAlong) {
    RadiaTraceHit hit;
    hit.found = false;
    hit.distanceAlong = distanceAlong;
    hit.normal = float3(0.0, 0.0, 1.0);
    hit.sum = MakeRadiaSurfaceSum();
    hit.strength = 1.0;
    hit.shaded = float4(0.0, 0.0, 0.0, 0.0);
    return hit;
}

// 맞은 표면에서 나가는 빛(노출을 곱한 값)이다.
float3 RadiaTraceRadiance(RadiaTraceHit hit) {
    return hit.shaded.w > 0.0
               ? hit.shaded.xyz
               : RadiaSurfaceValue(hit.sum) * (RadiaProbeRoot.probeField.z * preExposure * hit.strength);
}

// 되먹임의 자리(Radia/RadiaSurfaceFeedback.rsh의 control)다.
uint4 RadiaTraceFeedbackControl() {
    const uint tile = RadiaProbeRoot.probeFeedback.x;
    return uint4(tile & 255u, (tile >> 8u) & 255u, (tile >> 16u) & 255u, RadiaProbeRoot.probeFeedback.y);
}
