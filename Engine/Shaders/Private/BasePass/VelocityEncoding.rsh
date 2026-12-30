// velocity 계산이다(Docs/Design/Renderer 7.1·11.2절 — 현재 표본 → 이전 위치, 출력 정규화). 값은 jitter 없는 clip 위치 둘에서 구한 (이전 − 현재) viewport UV를 성분마다 [−2, 2]로
// 자른 것이다. 쓰지 않은 표본은 velocity 타깃 clear 값 (65504, 0)이 남는다(22.9절 RA8 —
// Shared/VelocityLayout.h).
#pragma once

#include "/Engine/Shared/VelocityLayout.h"

// clip 위치(jitter 없음) → viewport UV다(y 아래 방향 — UE ScreenAlignedPosition). w는
// VelocityMinClipW 아래로 내리지 않는다(카메라 뒤 이전 위치도 유한한 값 — clamp가 ±2로 자른다).
float2 VelocityViewportUv(float4 clip) {
    const float2 ndc = clip.xy / max(clip.w, VelocityMinClipW);
    return float2(ndc.x * 0.5 + 0.5, ndc.y * -0.5 + 0.5);
}

// 현재 표본에서 이전 위치로 가는 viewport UV 벡터다.
float2 EncodeVelocity(float4 currentClip, float4 previousClip) {
    const float2 velocity = VelocityViewportUv(previousClip) - VelocityViewportUv(currentClip);
    return clamp(velocity, -VelocityMaxMagnitude, VelocityMaxMagnitude);
}

// 장면 velocity 타깃의 값이다(54.1절 5): xy는 EncodeVelocity, z는 깊이 비 이전 device Z ÷ 현재 device Z − 1
// (정지 0, 멀어진 물체 양수 — reversed-Z), w는 화소 표시다. OpenGL 타깃(RG16Float)에는 xy만 남는다.
float4 EncodeSceneVelocity(float4 currentClip, float4 previousClip, float pixelFlags) {
    const float currentDeviceZ = currentClip.z / max(currentClip.w, VelocityMinClipW);
    const float previousDeviceZ = previousClip.z / max(previousClip.w, VelocityMinClipW);
    const float depthRatio = previousDeviceZ / max(currentDeviceZ, VelocityMinDeviceZ) - 1.0;
    return float4(EncodeVelocity(currentClip, previousClip),
                  clamp(depthRatio, -VelocityMaxDepthRatio, VelocityMaxDepthRatio), pixelFlags);
}
