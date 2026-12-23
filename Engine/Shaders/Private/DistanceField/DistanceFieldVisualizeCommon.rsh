// 거리장 시각화 CS 둘이 함께 쓰는 광선과 조명이다(Docs/Design/Renderer 37.5d절 — UE DistanceFieldVisualization.usf).
//
// include하기 전에 파라미터 묶음이 visualizeSkyCube(convolved cube — trilinear clamp)와
// visualizeSkyIrradiance(SH)를, root 상수 DistanceFieldVisualizeRoot가 visualizeControl(출력 폭, 높이, 줄인 배율,
// 객체 수)과 visualizeOptions(객체 색 없음, 0, 0, 0)를 선언해야 한다.
#pragma once

#include "/Engine/Generated/RendererShaders/SceneConstants.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

#define SKY_LIGHTING_IRRADIANCE visualizeSkyIrradiance
#include "/Engine/Private/Lighting/SkyLightingCube.rsh"
#include "/Engine/Private/Lighting/SkyLightingSh.rsh"

// 추적하는 거리(cm)다.
static const float DistanceFieldVisualizeRange = 100000.0;
// directional 광원이 없는 장면의 조명이다.
static const float3 DistanceFieldVisualizeLightColor = float3(10.0, 10.0, 10.0);
static const float3 DistanceFieldVisualizeLightDirection = float3(0.707, 0.0, 0.707);

struct DistanceFieldVisualizeRay {
    // 카메라에 상대적인 world(cm)와 단위 벡터다.
    float3 start;
    float3 direction;
};

// 출력 픽셀 좌표(중심은 + 0.5)를 지나는 카메라 광선이다. 원근과 직교 투영에 모두 맞게 가까운 면의 점에서
// 시작한다.
DistanceFieldVisualizeRay MakeDistanceFieldVisualizeRay(float2 pixel) {
    const float2 uv = pixel * float(DistanceFieldVisualizeRoot.visualizeControl.z) * invRenderSize;
    const float2 clip = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    const float4 front = mul(float4(clip, 1.0, 1.0), clipToTranslatedWorld);
    const float4 behind = mul(float4(clip, 0.5, 1.0), clipToTranslatedWorld);
    DistanceFieldVisualizeRay ray;
    ray.start = front.xyz / front.w;
    ray.direction = normalize(behind.xyz / behind.w - ray.start);
    return ray;
}

// 맞은 자리의 색이다: 대표 directional의 Lambert와 sky 확산만으로 위치와 법선의 오류를 드러낸다.
float3 DistanceFieldVisualizeSurface(float3 normal, float3 albedo) {
    const bool lit = any(sceneMainLightIlluminance.rgb > 0.0);
    const float3 lightColor = lit ? sceneMainLightIlluminance.rgb : DistanceFieldVisualizeLightColor;
    const float3 lightDirection = lit ? sceneMainLightDirection.xyz : DistanceFieldVisualizeLightDirection;
    float3 lighting = lightColor * saturate(dot(lightDirection, normal));
    if (SkyLightingPresent()) {
        lighting += SkyLightingShDiffuse(normal) * skyLightColor.rgb;
    }

    return lighting * albedo * preExposure;
}

// 빗나간 광선의 색이다.
float3 DistanceFieldVisualizeMiss(float3 direction) {
    float3 color = float3(0.0, 0.0, 0.0);
    if (SkyLightingPresent()) {
        color = SkyLightingCubeReflection(visualizeSkyCube, visualizeSkyCubeSampler, direction, 0.0);
    }

    return color * preExposure;
}
