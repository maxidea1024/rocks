// 화면의 표면이 지난 프레임에 있던 자리를 구한다(Docs/Design/Renderer 37.5m절 4·6, UE GetHistoryScreenPosition).
// RadiaProbeCommon.rsh의 파라미터에서 sceneVelocity를 쓴다.
#pragma once

#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Shared/VelocityLayout.h"

// 화면의 속도가 이 비율(깊이 대비)을 넘으면 움직인 것이다.
static const float RadiaProbeMovingSpeed = 0.005;
static const float RadiaProbeMovingMinDepth = 100.0;

struct RadiaReprojection {
    // 지난 화면의 UV(왼쪽 위가 0)다. 지난 카메라 뒤에 있던 점은 (−1, −1)이다.
    float2 uv;
    // 그때의 view 깊이(cm)다.
    float depth;
    // 표면이 스스로 움직인 거리(cm)다. 카메라가 움직인 몫은 뺀다.
    float motion;
};

// 화면 UV(왼쪽 위가 0)다. 앞에 있지 않은 점은 부르는 쪽이 거른다.
float2 RadiaScreenUv(float4 clip) {
    const float2 screen = clip.xy / max(clip.w, 1.0e-6);
    return float2(screen.x * 0.5 + 0.5, 0.5 - screen.y * 0.5);
}

// pixel은 view 사각형 안의 좌표, position은 카메라에 상대적인 world(cm), depth는 view 깊이다.
RadiaReprojection ReprojectRadiaSurface(float2 pixel, float3 position, float depth) {
    precise const float3 cameraDelta =
        (cameraPositionHigh - prevCameraPositionHigh) + (cameraPositionLow - prevCameraPositionLow);
    const float3 moved = position + cameraDelta;
    const float4 clip = mul(float4(moved, 1.0), prevTranslatedWorldToClipNoJitter);
    const float2 stillUv = RadiaScreenUv(clip);
    RadiaReprojection result;
    result.uv = clip.w > 0.0 ? stillUv : float2(-1.0, -1.0);
    result.depth = mul(float4(moved, 1.0), prevTranslatedWorldToView).z;
    result.motion = 0.0;
    if (RadiaProbeHas(RadiaProbeFlagVelocity)) {
        const float4 velocity = sceneVelocity.Load(int3(int2(viewRectMin + pixel), 0));
        if (velocity.x < VelocityNotWrittenMarker) {
            const float2 currentUv = RadiaScreenUv(mul(float4(position, 1.0), translatedWorldToClipNoJitter));
            const bool orthographic = viewToClip[3][3] >= 1.0;
            const float scale = orthographic ? 1.0 : depth;
            result.uv = currentUv + velocity.xy;
            result.motion =
                length((result.uv - stillUv) * 2.0 * float2(1.0 / viewToClip[0][0], 1.0 / viewToClip[1][1])) * scale;
            // z는 device Z의 비 − 1이다. 원근의 깊이는 device Z에 반비례한다.
            result.depth = orthographic ? result.depth : depth / max(1.0 + velocity.z, 1.0e-6);
        }
    }

    return result;
}

// 맞은 표면이 probe에서 볼 때 움직이는가다(UE IsTraceMoving). 앞의 둘은 한 프레임에 움직인 거리(cm)다.
bool RadiaProbeHitMoves(float hitMotion, float probeMotion, float probeDepth) {
    return abs(hitMotion - probeMotion) > RadiaProbeMovingSpeed * max(probeDepth, RadiaProbeMovingMinDepth);
}
