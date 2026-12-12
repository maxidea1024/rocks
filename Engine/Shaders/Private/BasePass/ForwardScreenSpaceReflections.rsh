// Forward+ screen-space 반사다(Docs/Design/Renderer 34.2절 RS10d — UE MobileSSR.ush:29–58 forward 갈래, MOBILE_SSR_QUALITY
// 미정의 = 8 step·velocity 없음). 설정을 켜고 컴파일한 불투명·masked 머티리얼(FORWARD_SCREEN_SPACE_REFLECTIONS 1)의
// Forward+ base pass가 픽셀마다 off-specular 방향 ray 하나를 HZB로 추적해 이전 프레임 추적 색을 읽는다. 결과 rgb는 이전
// preExposure를 뺀 값(셰이더 출력 끝에서 현재 preExposure를 곱한다)이고 a는 IBL을 가리는 비율이다. CPU 짝은
// Renderer/ScreenSpaceReflections.h ComputeForwardScreenSpaceReflectionReference다.
#pragma once

#include "/Engine/Generated/RendererShaders/ForwardScreenSpaceReflectionConstants.rsh"
#include "/Engine/Generated/RendererShaders/MeshPassParameters.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

#define SSR_HZB_TEXTURE forwardSsrHzb
#include "/Engine/Private/Lighting/ScreenSpaceRayCast.rsh"

// forward 갈래의 step 수(UE MOBILE_SSR_QUALITY 0 → 8)다.
static const uint ForwardSsrSteps = 8u;

// 픽셀 하나의 SSR이다. position은 translated world 셰이딩 위치, normal·cameraVector는 조명이 쓰는 단위 벡터, roughness는
// 바닥층 roughness다. 세기가 0이거나 roughness가 한계 Z를 넘거나 Unlit이면 0이다(UE IsMobileSSREnabled·
// MobileSSR.ush:37).
float4 ForwardScreenSpaceReflection(float3 position, float3 normal, float3 cameraVector, float roughness, float4 svPosition,
                                    uint shadingModel) {
    const float intensity = forwardSsrIntensity.x;
    const float cutoff = forwardSsrIntensity.z;
    if (!(intensity > 0.0) || roughness > cutoff || shadingModel == ShadingModelUnlit) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // off-specular 방향(UE GetOffSpecularPeakReflectionDir — 정규화하지 않는다)이다.
    const float a = roughness * roughness;
    const float3 mirror = 2.0 * dot(cameraVector, normal) * normal - cameraVector;
    const float3 direction = lerp(normal, mirror, (1.0 - a) * (sqrt(1.0 - a) + a));
    const float stepOffset = ScreenRayInterleavedGradientNoise(svPosition.xy, forwardSsrControl.x) - 0.5;
    const float sceneDepth = mul(float4(position, 1.0), translatedWorldToView).z;
    float3 hitUvz;
    if (!SsrRayCast(position, direction, roughness, sceneDepth, ForwardSsrSteps, stepOffset, forwardSsrHzbUvFactor,
                    hitUvz)) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // 맞은 곳의 이전 화면(카메라 재투영만 — UE forward는 velocity를 읽지 않는다)과 vignette, 점 표본 색이다.
    const float2 screen = float2(hitUvz.x * 2.0 - 1.0, 1.0 - hitUvz.y * 2.0);
    const float4 prevClip = mul(float4(screen, hitUvz.z, 1.0), forwardSsrClipToPrevClip);
    const float2 prevScreen = prevClip.xy / prevClip.w;
    const float vignette = min(SsrVignette(screen), SsrVignette(prevScreen));
    const float4 minMax = forwardSsrPrevUvMinMax;
    const float2 uv = clamp(prevScreen * forwardSsrPrevScaleBias.xy + forwardSsrPrevScaleBias.zw, minMax.xy, minMax.zw);
    uint width = 0u;
    uint height = 0u;
    forwardSsrColor.GetDimensions(width, height);
    const float3 color = forwardSsrColor.Load(int3(SsrTexel(uv, int2(width, height)), 0)).rgb;
    const float fade = saturate(2.0 - forwardSsrIntensity.w * roughness);
    float4 reflection = float4(-min(-color, 0.0), 1.0) * (vignette * intensity * fade);
    reflection.rgb *= forwardSsrIntensity.y;
    return reflection;
}
