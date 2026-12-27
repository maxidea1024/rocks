// 경로가 보는 하늘빛이다(Docs/Design/RayScene 13.1절). 대기를 경로 안에서 적분하는 view에서는 하늘이 대기에서 나오므로 sky
// light를 쓰지 않는다. PathTracingCommon.rsh 뒤에, RadiaSkyRadiance.rsh의 자원을 선언하고 include한다.
//
// 사용 예:
//   const float3 light = path.weight * PathSkyRadiance(direction);
#pragma once

#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"
#include "/Engine/Private/Radia/RadiaSkyRadiance.rsh"

// 노출을 곱하지 않은 밝기다.
float3 PathSkyRadiance(float3 direction) {
    float3 sky = float3(0.0, 0.0, 0.0);
    if (!PathTracingHas(PathTracingAtmosphere)) {
        sky = RadiaSkyRadiance(direction, 0.0);
    }

    return sky;
}
