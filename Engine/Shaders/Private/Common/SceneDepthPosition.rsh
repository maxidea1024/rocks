// 장면 깊이에서 위치와 법선을 되돌린다(Docs/Design/EngineShaders 4.1절 A01, UE SvPositionToTranslatedWorld·
// ReconstructNormalFromDepthBuffer). 위치는 카메라에 상대적인 world(cm)다. 깊이는 정수 Load로만 읽는다.
//
// 사용 예:
//   const float3 position = ScreenToTranslatedWorld(float2(pixel) + 0.5, sceneDepth.Load(int3(pixel, 0)));
//   const float3 normal = normalize(ReconstructNormalFromDepth(sceneDepth, pixel, size - 1));
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

// screenPosition은 SV_Position과 같은 버퍼 픽셀 좌표(중심은 0.5)다.
float3 ScreenToTranslatedWorld(float2 screenPosition, float deviceZ) {
    const float2 ndc =
        ((screenPosition - viewRectMin) * invRenderSize) * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 h = mul(float4(ndc, deviceZ, 1.0), clipToTranslatedWorld);
    return h.xyz / h.w;
}

// 화면 UV와 view 깊이에서 그 프레임의 카메라에 상대적인 world 위치(cm)다.
float3 TranslatedWorldAt(float2 uv, float depth, float4x4 projection, float4x4 worldToView) {
    const float2 screen = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    const float w = depth * projection[2][3] + projection[3][3];
    const float2 across = (screen * w - depth * float2(projection[2][0], projection[2][1]) -
                           float2(projection[3][0], projection[3][1])) /
                          float2(projection[0][0], projection[1][1]);
    // 회전만 있는 행렬이라 view 축은 열이다.
    const float3x3 axes = (float3x3)worldToView;
    return mul(axes, float3(across, depth));
}

// 두 이웃 가운데 가까운 쪽과의 차이다. 깊이가 끊긴 곳에서 같은 표면의 기울기를 고른다.
float TakeSmallerAbsDelta(float left, float mid, float right) {
    const float a = mid - left;
    const float b = right - mid;
    return abs(a) < abs(b) ? a : b;
}

// 카메라 쪽을 향하는 법선이다(정규화하지 않는다). 이웃은 [0, maximum]으로 자른다.
float3 ReconstructNormalFromDepth(Texture2D<float> depth, int2 pixel, int2 maximum) {
    const float deviceZ = depth.Load(int3(clamp(pixel, int2(0, 0), maximum), 0));
    const float left = depth.Load(int3(clamp(pixel + int2(-1, 0), int2(0, 0), maximum), 0));
    const float top = depth.Load(int3(clamp(pixel + int2(0, -1), int2(0, 0), maximum), 0));
    const float right = depth.Load(int3(clamp(pixel + int2(1, 0), int2(0, 0), maximum), 0));
    const float bottom = depth.Load(int3(clamp(pixel + int2(0, 1), int2(0, 0), maximum), 0));
    const float ddx = TakeSmallerAbsDelta(left, deviceZ, right);
    const float ddy = TakeSmallerAbsDelta(top, deviceZ, bottom);
    const float2 center = float2(pixel) + 0.5;
    const float3 mid = ScreenToTranslatedWorld(center, deviceZ);
    const float3 rightVector = ScreenToTranslatedWorld(center + float2(1.0, 0.0), deviceZ + ddx) - mid;
    const float3 downVector = ScreenToTranslatedWorld(center + float2(0.0, 1.0), deviceZ + ddy) - mid;
    return cross(rightVector, downVector);
}
