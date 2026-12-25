// Radia surface cache atlas의 부호화다(Docs/Design/Renderer 37.5g절 3.3 — UE LumenSurfaceCache.ush).
// 자원을 쓰지 않는다.
//
//   깊이: 카드 앞면 0, 뒷면 1. 정확히 1은 "표면 없음"이다.
//   색: 확산 색의 제곱근이다.
//   법선: 카드 평면 공간(x 오른쪽, y 위, z 카드가 보는 쪽)의 xy × 0.5 + 0.5다.
#pragma once

// 16 bit 정규화 깊이에서 1로 반올림되지 않는 가장 큰 값이다.
static const float RadiaSurfaceMaxDepth = 65533.5 / 65535.0;

float EncodeRadiaSurfaceDepth(float depth, bool valid) {
    return valid ? min(depth, RadiaSurfaceMaxDepth) : 1.0;
}

bool RadiaSurfaceValid(float depth) {
    return depth < 1.0;
}

float3 DecodeRadiaSurfaceAlbedo(float3 encoded) {
    return encoded * encoded;
}

float3 DecodeRadiaSurfaceNormal(float2 encoded) {
    const float2 plane = encoded * 2.0 - 1.0;
    return float3(plane, sqrt(max(1.0 - dot(plane, plane), 0.0001)));
}

float2 EncodeRadiaSurfaceNormal(float3 normal) {
    return saturate(normal.xy * 0.5 + 0.5);
}
