// velocity 계산이다(Docs/Design/Renderer 7.1·11.2절 — 현재 표본 → 이전 위치, 출력 정규화, RG16Float).
// 값은 jitter 없는 clip 위치 둘에서 구한 (이전 − 현재) viewport UV다. 정지 물체 표지(쓰지 않은 표본과
// 0 velocity의 구분)는 소비자(temporal — RS6)와 함께 RS0a2에서 정한다.
#pragma once

// clip 위치(jitter 없음) → viewport UV다(y 아래 방향 — UE ScreenAlignedPosition).
float2 VelocityViewportUv(float4 clip) {
    const float2 ndc = clip.xy / clip.w;
    return float2(ndc.x * 0.5 + 0.5, ndc.y * -0.5 + 0.5);
}

// 현재 표본에서 이전 위치로 가는 viewport UV 벡터다.
float2 EncodeVelocity(float4 currentClip, float4 previousClip) {
    return VelocityViewportUv(previousClip) - VelocityViewportUv(currentClip);
}
