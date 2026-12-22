// 광원 함수 atlas 표본이다(Docs/Design/Renderer 32.14.7절 RS9e4 — UE LightFunctionAtlasCommon.usf
// GetLocalLightFunctionCommon). 광원 함수 slot은 광원 profile atlas(2D 배열)의 slice 하나 왼쪽 위이고, 광원 정보는
// forward 광원 데이터 뒤 float4 LIGHT_FUNCTION_INFO_FLOAT4_COUNT개다(시작 번호는 광원 칸 7.w — 0이면 광원 함수
// 없음). CPU 짝은 Renderer/LightFunctionAtlas.h PackLightFunctionInfo와 Sandbox ForwardLightingReference다.
//
// 정보 배치(UE FAtlasLightInfoData의 값을 비트 묶음 없이 float로):
//   0: (fade 거리, 끈 밝기, 광원 종류(ForwardLightKind*), tan — spot 바깥 원뿔·rect cone, 그 밖 −1)
//   1–3: translated world → light × 축척 행렬의 열 0·1·2(float4(P, 1)과 내적 — 광원 방향·오른쪽·위 축)
//   4: (slice, slot 최소 U, 최소 V, slot UV 크기)
//
// 포함하기 전에 DIRECT_LIGHTING_LIGHT_DATA, DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS(_SAMPLER), View 상수
// (viewToTranslatedWorld)가 있어야 한다.
#pragma once

#include "/Engine/Shared/LightFunctionAtlasDefinitions.h"

static const float LightFunctionPi = 3.14159265358979323846;

// UE GetLocalLightFunctionCommon의 fade 앞 몫이다: 광원 공간 벡터 v = (P × 행렬).zyx로 UV(spot: xy/(z·tan)·0.5 +
// 0.5, point: 구면 좌표, rect: tan > 0이면 spot 식, 그 밖 xy)를 정하고 frac → slot 표본의 제곱(감마 풀기)이다.
// infoRow > 0이어야 한다(반투명 조명 볼륨 광원 PS 경로는 fade 없이 이 값을 쓴다 — Renderer 52.8절).
float LightFunctionAtlasSample(float3 P, uint kind, uint row) {
    const float4 parameters = DIRECT_LIGHTING_LIGHT_DATA[row];
    const float4 axisZ = DIRECT_LIGHTING_LIGHT_DATA[row + 1u];
    const float4 axisY = DIRECT_LIGHTING_LIGHT_DATA[row + 2u];
    const float4 axisX = DIRECT_LIGHTING_LIGHT_DATA[row + 3u];
    const float4 slot = DIRECT_LIGHTING_LIGHT_DATA[row + 4u];
    const float4 position = float4(P, 1.0);
    // UE HomogeneousShadowPosition.zyx(행렬이 affine이라 w = 1)다.
    const float3 lightVector = float3(dot(position, axisX), dot(position, axisY), dot(position, axisZ));
    const float tanAngle = parameters.w;
    float2 uv = lightVector.xy;
    if (kind == ForwardLightKindSpot || (kind == ForwardLightKindRect && tanAngle > 0.0)) {
        uv = lightVector.xy / (lightVector.z * tanAngle) * 0.5 + 0.5;
    } else if (kind == ForwardLightKindPoint) {
        const float3 unit = normalize(lightVector);
        uv = float2((atan2(unit.y, unit.x) + LightFunctionPi) / (2.0 * LightFunctionPi), acos(unit.z) / LightFunctionPi);
    }

    uv = frac(uv);
    const float2 atlasUv = slot.yz + saturate(uv) * slot.w;
    float value = DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS
                      .SampleLevel(DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER, float3(atlasUv, slot.x), 0.0)
                      .r;
    return value * value;
}

// UE GetLocalLightFunctionCommon이다: atlas 표본(LightFunctionAtlasSample) → 카메라 거리 fade(끈 밝기로)다.
float ComputeLightFunctionMultiplier(float3 P, uint kind, float infoRow) {
    if (!(infoRow > 0.0)) {
        return 1.0;
    }

    const uint row = (uint)infoRow;
    const float4 parameters = DIRECT_LIGHTING_LIGHT_DATA[row];
    const float value = LightFunctionAtlasSample(P, kind, row);
    // UE ApplyLightFunctionFade — 카메라(view 원점)에서의 거리다.
    const float viewDistance = length(viewToTranslatedWorld[3].xyz - P);
    const float fade = parameters.x;
    // fade 거리 0 이하는 끈 밝기다(UE saturate(−d ÷ 0) = 0 — 0 ÷ 0 NaN을 피한다).
    const float alpha = fade > 0.0 ? saturate((fade - viewDistance) / (fade * 0.2)) : 0.0;
    return lerp(parameters.y, value, alpha);
}
