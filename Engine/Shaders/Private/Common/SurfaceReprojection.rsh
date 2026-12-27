// 화면의 표면이 지난 프레임에 있던 자리를 구한다(UE GetHistoryScreenPosition). View 상수를 읽는다.
//
// 사용 예:
//   const SurfaceReprojection past = ReprojectSurface(position, depth, true, sceneVelocity.Load(texel));
//   if (all(past.uv >= 0.0) && all(past.uv < 1.0)) { ... past.uv의 이력을 past.depth와 견준다 ... }
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Shared/VelocityLayout.h"

struct SurfaceReprojection {
    // 지난 화면의 UV(왼쪽 위가 0)다. 지난 카메라 뒤에 있던 점은 (−1, −1)이다.
    float2 uv;
    // 그때의 view 깊이(cm)다.
    float depth;
    // 표면이 스스로 움직인 거리(cm)다. 카메라가 움직인 몫은 뺀다.
    float motion;
};

// 화면 UV(왼쪽 위가 0)다. 앞에 있지 않은 점은 부르는 쪽이 거른다.
float2 ScreenUvOfClip(float4 clip) {
    const float2 screen = clip.xy / max(clip.w, 1.0e-6);
    return float2(screen.x * 0.5 + 0.5, 0.5 - screen.y * 0.5);
}

// position은 카메라에 상대적인 world(cm), depth는 view 깊이다. velocity는 velocity 텍스처의 값이고 hasVelocity가 거짓이면
// 읽지 않는다.
SurfaceReprojection ReprojectSurface(float3 position, float depth, bool hasVelocity, float4 velocity) {
    precise const float3 cameraDelta =
        (cameraPositionHigh - prevCameraPositionHigh) + (cameraPositionLow - prevCameraPositionLow);
    const float3 moved = position + cameraDelta;
    const float4 clip = mul(float4(moved, 1.0), prevTranslatedWorldToClipNoJitter);
    const float2 stillUv = ScreenUvOfClip(clip);
    SurfaceReprojection result;
    result.uv = clip.w > 0.0 ? stillUv : float2(-1.0, -1.0);
    result.depth = mul(float4(moved, 1.0), prevTranslatedWorldToView).z;
    result.motion = 0.0;
    if (hasVelocity && velocity.x < VelocityNotWrittenMarker) {
        const float2 currentUv = ScreenUvOfClip(mul(float4(position, 1.0), translatedWorldToClipNoJitter));
        const bool orthographic = viewToClip[3][3] >= 1.0;
        const float scale = orthographic ? 1.0 : depth;
        result.uv = currentUv + velocity.xy;
        result.motion =
            length((result.uv - stillUv) * 2.0 * float2(1.0 / viewToClip[0][0], 1.0 / viewToClip[1][1])) * scale;
        // z는 device Z의 비 − 1이다. 원근의 깊이는 device Z에 반비례한다.
        result.depth = orthographic ? result.depth : depth / max(1.0 + velocity.z, 1.0e-6);
    }

    return result;
}
