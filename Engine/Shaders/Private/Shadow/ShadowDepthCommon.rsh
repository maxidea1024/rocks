// 그림자 depth 공통 함수다(Docs/Design/Renderer 26.6절 RS3b — UE ShadowDepthVertexShader.usf
// TransformShadowDirectional·ComputeDepthBiasDirectionalSpot, ShadowDepthPixelShader.usf). 그림자 view 상수
// (공유 slot ShadowDepth)의 타일 clip 행렬로 투영하고, 저장 깊이는 보통 Z 선형 깊이 + bias다(LessEqual,
// clear 1). directional은 근평면 앞 정점을 근평면에 붙인다(pancaking — UE bClampToNearPlane). slope bias의
// 법선은 화면 미분으로 구한 면 법선이다(위치 전용 정점 입력을 쓰기 위해 — UE는 정점 법선, 26.6절).
#pragma once

#include "/Engine/Generated/RendererShaders/ShadowDepthConstants.rsh"

bool ShadowDepthIsDirectional() {
    return shadowLightAxis.w > 0.5;
}

float4 ShadowDepthClipPosition(float3 translatedWorldPosition) {
    float4 clip = mul(float4(translatedWorldPosition, 1.0), shadowTranslatedWorldToClip);
    if (ShadowDepthIsDirectional() && clip.z < 0.0) {
        clip.z = 0.0;
    }

    return clip;
}

// 선형 깊이다(directional: clip z — pancaking과 같게 0 아래는 0, local: (w − near)/(far − near)).
float ShadowDepthLinear(float3 translatedWorldPosition) {
    const float4 clip = mul(float4(translatedWorldPosition, 1.0), shadowTranslatedWorldToClip);
    return ShadowDepthIsDirectional() ? max(clip.z, 0.0)
                                      : (clip.w - shadowLinearDepth.x) * shadowLinearDepth.y;
}

// 저장할 깊이다: 선형 깊이 + 상수 bias + slope·slope bias(UE ComputeDepthBiasDirectionalSpot).
float ShadowDepthValue(float3 translatedWorldPosition) {
    // 이웃 화소 위치 차가 0이면(아주 큰 좌표·퇴화) 면 법선이 없다 — slope 상한을 쓴다.
    const float3 faceCross = cross(ddx(translatedWorldPosition), ddy(translatedWorldPosition));
    const float crossLengthSquared = dot(faceCross, faceCross);
    const float NoL = crossLengthSquared > 0.0 ? abs(dot(faceCross, shadowLightAxis.xyz)) * rsqrt(crossLengthSquared)
                                               : 0.0;
    const float maxSlope = shadowDepthBias.z;
    const float slope = clamp(NoL > 0.0 ? sqrt(saturate(1.0 - NoL * NoL)) / NoL : maxSlope, 0.0, maxSlope);
    return saturate(ShadowDepthLinear(translatedWorldPosition) + shadowDepthBias.x + slope * shadowDepthBias.y);
}
