// 화면의 표면이 지난 프레임에 있던 자리를 구한다(Docs/Design/Renderer 37.5m절 4·6, UE GetHistoryScreenPosition).
// RadiaProbeCommon.rsh의 파라미터에서 sceneVelocity를 쓴다.
#pragma once

#include "/Engine/Private/Common/SurfaceReprojection.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

// 화면의 속도가 이 비율(깊이 대비)을 넘으면 움직인 것이다.
static const float RadiaProbeMovingSpeed = 0.005;
static const float RadiaProbeMovingMinDepth = 100.0;

typedef SurfaceReprojection RadiaReprojection;

// 화면 UV(왼쪽 위가 0)다. 앞에 있지 않은 점은 부르는 쪽이 거른다.
float2 RadiaScreenUv(float4 clip) {
    return ScreenUvOfClip(clip);
}

// pixel은 view 사각형 안의 좌표, position은 카메라에 상대적인 world(cm), depth는 view 깊이다.
RadiaReprojection ReprojectRadiaSurface(float2 pixel, float3 position, float depth) {
    const bool hasVelocity = RadiaProbeHas(RadiaProbeFlagVelocity);
    float4 velocity = float4(0.0, 0.0, 0.0, 0.0);
    if (hasVelocity) {
        velocity = sceneVelocity.Load(int3(int2(viewRectMin + pixel), 0));
    }

    return ReprojectSurface(position, depth, hasVelocity, velocity);
}

// 맞은 표면이 probe에서 볼 때 움직이는가다(UE IsTraceMoving). 앞의 둘은 한 프레임에 움직인 거리(cm)다.
bool RadiaProbeHitMoves(float hitMotion, float probeMotion, float probeDepth) {
    return abs(hitMotion - probeMotion) > RadiaProbeMovingSpeed * max(probeDepth, RadiaProbeMovingMinDepth);
}
